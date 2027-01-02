/* Native text entry in editable HTML. The DOM range is the caret. Pages
   that handle keydown or beforeinput themselves keep control of the edit. */

static const char *jd_edit_state(const char *s) {
    if (s && (!*s || w_same_fold(s,"true"))) return "true";
    if (s && w_same_fold(s,"false")) return "false";
    if (s && w_same_fold(s,"plaintext-only")) return "plaintext-only";
    return "inherit";
}

/* Stop inheritance at false, including when a nested editor starts
   inside a read-only panel. A native control has its own keyboard path. */
static int jd_edit_host(int node) {
    int host = -1;
    if (!jd_open || node < 0 || node >= jd_doc->count) return -1;
    for (int x=node; x>=0; x=jd_doc->nodes[x].parent) {
        if (!jd_is_element(x)) continue;
        int tag = jd_doc->nodes[x].tag;
        if (tag == T_INPUT || tag == T_SELECT || tag == T_BUTTON || tag == T_TEXTAREA ||
            tag == T_SCRIPT || tag == T_STYLE || tag == T_IFRAME) break;
        const char *v = jd_attr(x,"contenteditable");
        if (!v) continue;
        const char *mode = jd_edit_state(v);
        if (*mode == 'f') break;
        if (*mode != 'i') host = x;
    }
    return host;
}

static jval nat_is_editable(jctx *J, jval t, jval *a, int n) {
    (void)J; (void)a; (void)n;
    return js_bool(jd_edit_host(jd_el_of(t)) >= 0);
}

static jval nat_edit_mode(jctx *J, jval t, jval *a, int n) {
    (void)a; (void)n;
    int x = jd_el_of(t);
    return x < 0 ? jd_illegal(J) : jd_str(jd_edit_state(jd_attr(x,"contenteditable")));
}

static jval nat_set_edit_mode(jctx *J, jval t, jval *a, int n) {
    int x = jd_el_of(t);
    if (x < 0) return jd_illegal(J);
    jstr *v = js_to_str(J,js_arg(a,n,0));
    if (!v || J->sig != JS_OK) return js_undef();
    const char *mode = jd_edit_state(v->s);
    if (!v->len || v->len != (u32)w_len(v->s) || (*mode == 'i' && !w_same_fold(v->s,"inherit")))
        return js_throw_dom(J,"SyntaxError","expected true, false, plaintext-only or inherit");
    if (*mode == 'i') jd_attr_remove(x,"contenteditable");
    else jd_attr_set(x,"contenteditable",mode);
    return js_undef();
}

static int jd_edit_range(int host, jrange *r) {
    return host >= 0 && jd_sel_range && jd_range_get(&jd_J,js_from_obj(jd_sel_range),r) &&
        jd_edit_host(r->sn) == host && jd_edit_host(r->en) == host;
}

static int jd_edit_event(int host, int before, const char *type, const char *data) {
    jobj *ev = jd_new_event(jd_evkind("InputEvent"),before ? "beforeinput" : "input",1,before);
    if (!ev) return 1;
    js_set(&jd_J,ev,"isTrusted",js_bool(1));
    js_set(&jd_J,ev,"composed",js_bool(1));
    js_set(&jd_J,ev,"inputType",jd_str(type));
    js_set(&jd_J,ev,"data",data ? jd_str(data) : js_null());
    jval tv = jd_el_value(&jd_J,host);
    return jd_dispatch_to(ev,tv,tv);
}

/* Find the adjacent scalar across styled spans. Never walk through an
   embedded control, a noneditable child or a different editing host. */
static int jd_edit_step(int host, int *node, int *off, int back) {
    int x = *node, p = *off;
    for (;;) {
        int text = jd_kind(x) == JN_TEXT;
        if (text && (back ? p > 0 : p < jd_node_len(x))) {
            const char *s = jd_text_of(x);
            if (back) {
                do p--; while (p && ((u8)s[p] & 0xc0) == 0x80);
            } else {
                u32 cp;
                p += js_uchar(s+p, jd_node_len(x)-p, &cp);
            }
            *node = x;
            *off = p;
            return 1;
        }
        int next = text || (back && !p) ? -1 : jd_child_at(x,p-back);
        if (next >= 0) {
            if (jd_edit_host(next) != host || jd_doc->nodes[next].tag == T_BR) return 0;
            x = next;
            p = back ? jd_node_len(x) : 0;
        } else {
            if (x == host) return 0;
            p = jd_child_index(x) + !back;
            x = jd_doc->nodes[x].parent;
            if (x < 0) return 0;
        }
    }
}

static int jd_edit_scalar(int node, int off) {
    if (jd_kind(node) != JN_TEXT) return jd_is_element(node);
    return off >= 0 && off <= jd_node_len(node) && ((u8)jd_text_of(node)[off] & 0xc0) != 0x80;
}

/* Keep a little space for the next keystroke. Only the editor's own
   allocation is writable. If a script replaced that node's text, its
   arena offset changed and a new allocation is needed. */
static int jd_edit_saved = -1, jd_edit_at, jd_edit_cap;

static int jd_edit_fits(int x, int n) {
    return x == jd_edit_saved && jd_doc->nodes[x].text == jd_edit_at && n <= jd_edit_cap;
}

static void jd_edit_store(int x, const char *s, int n) {
    jd_record_text(x,jd_text_of(x));
    if (!jd_edit_fits(x,n)) {
        int spare = n < 128 ? 128 : n < 4096 ? n : 4096;
        if (jd_doc->used+n+spare+2 > jd_doc->arena_cap) spare=0;
        jd_edit_cap = n+spare;
        jd_edit_saved = x;
        jd_edit_at = jd_doc->used;
        jd_doc->nodes[x].text = jd_edit_at;
        jd_doc->used += jd_edit_cap+1;
    }
    for (int i=0; i<=n; i++) jd_doc->arena[jd_edit_at+i]=s[i];
    jd_touched();
}

/* Replace a selection without serialising its parent. Retaining text nodes
   matters for characterData observers and for editors tracking their spans. */
static int jd_edit_replace(int host, jrange r, const char *insert) {
    if (!jd_edit_scalar(r.sn,r.so) || !jd_edit_scalar(r.en,r.eo)) return 0;
    int n = (int)w_len(insert), x = r.sn, off = r.so;
    int text = jd_kind(x) == JN_TEXT;
    int len = text ? jd_node_len(x) : 0;
    int room = jd_doc->arena_cap - jd_doc->used - 2;
    int size = text && r.sn == r.en ? off+n+len-r.eo : len+n;
    if (size > room && (!text || !jd_edit_fits(x,size))) return 0;
    if (!text && n && jd_doc->count >= DOM_NODES) return 0;
    if (r.sn != r.en || (!text && r.so != r.eo)) {
        if (jd_cmp_points(r.sn,r.so,r.en,r.eo) >= 0) return 0;
        /* Don't tear out an island that the user cannot type into. */
        int count = 0;
        for (int i=jd_walk_first(host); i>=0; i=jd_walk_next(i,host)) {
            if (++count > 4096) return 0;
            if (jd_is_element(i) && jd_edit_host(i) != host && jd_range_contains(&r,i)) return 0;
        }
        if (len + n + len + jd_node_len(r.en) + 2 > room) return 0;
        jobj *o = jd_range_new(&jd_J,0);
        if (!o) return 0;
        jd_range_put(o,&r);
        jd_range_contents_op(&jd_J,js_from_obj(o),0);
        if (!jd_range_get(&jd_J,js_from_obj(o),&r) || r.sn != r.en || r.so != r.eo) return 0;
        len = text ? jd_node_len(x) : 0;
    }
    if (text) {
        size = off+n+len-r.eo;
        char *buf = (char *)malloc(size+1);
        if (!buf) return 0;
        const char *s = jd_text_of(x);
        for (int i=0; i<off; i++) buf[i]=s[i];
        for (int i=0; i<n; i++) buf[off+i]=insert[i];
        for (int i=r.eo; i<len; i++) buf[off+n+i-r.eo]=s[i];
        buf[size]=0;
        jd_edit_store(x,buf,size);
        free(buf);
        off += n;
    } else if (n) {
        int t = jd_new_text(insert,n);
        if (t < 0) return 0;
        jd_insert(x,t,jd_child_at(x,off));
        x = t;
        off = n;
    }
    jd_sel_set(&jd_J,x,off,x,off);
    return 1;
}

static int jd_edit_active(void) {
    return jd_open && !jd_spent() ? jd_edit_host(jsdom_active()) : -1;
}

/* The caller handles system shortcuts and supplies clipboard text only
   for an actual paste gesture. */
__attribute__((unused)) static int jsdom_edit_key(u32 key, int shift, int letter, const char *paste) {
    int host = jd_edit_active();
    if (host < 0) return 0;
    jrange r;
    if (!jd_edit_range(host,&r)) {
        int x = host;
        while (jd_doc->nodes[x].first >= 0 && jd_edit_host(jd_doc->nodes[x].first)==host &&
               jd_doc->nodes[jd_doc->nodes[x].first].tag != T_BR)
            x = jd_doc->nodes[x].first;
        r = (jrange){x,0,x,0};
        jd_sel_set(&jd_J,x,0,x,0);
    }
    if (letter == 'a') {
        jd_sel_set(&jd_J,host,0,host,jd_node_len(host));
        return 1;
    }
    int empty = r.sn == r.en && r.so == r.eo;
    if (!letter && (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_HOME || key == KEY_END)) {
        int x = jd_sel_reverse ? r.sn : r.en, p = jd_sel_reverse ? r.so : r.eo;
        if (key == KEY_HOME || key == KEY_END) p = key == KEY_HOME ? 0 : jd_node_len(x);
        else if (!shift && !empty) {
            x = key == KEY_LEFT ? r.sn : r.en;
            p = key == KEY_LEFT ? r.so : r.eo;
        } else if (!jd_edit_step(host,&x,&p,key == KEY_LEFT)) return 1;
        int an = jd_sel_reverse ? r.en : r.sn, ao = jd_sel_reverse ? r.eo : r.so;
        jd_sel_set(&jd_J,shift ? an : x,shift ? ao : p,x,p);
        return 1;
    }
    char typed[5] = {0};
    const char *type, *data = 0, *insert = "";
    if (letter == 'v') {
        if (!paste || !*paste) return 1;
        type = "insertFromPaste";
        data = insert = paste;
    } else if (letter == 'x') {
        if (empty) return 1;
        type = "deleteByCut";
    } else if (letter) return 0;
    else if (key == '\b' || key == KEY_DELETE) {
        type = key == '\b' ? "deleteContentBackward" : "deleteContentForward";
    } else if (key == '\n' || key == '\r') {
        type = "insertLineBreak";
        insert = "\n";
    } else if (key >= 32 && !KEY_IS_SPECIAL(key) && key <= 0x10ffff && !(key >= 0xd800 && key <= 0xdfff)) {
        type = "insertText";
        typed[html_utf8(key,typed)] = 0;
        data = insert = typed;
    } else return 0;

    /* An event can remove the host, move the selection, transfer focus or
       do its own rendering. In those cases abandon the pending default. */
    jrange now;
    if (jd_edit_event(host,1,type,data) || host != jd_edit_active() || !jd_edit_range(host,&now) ||
        now.sn != r.sn || now.so != r.so || now.en != r.en || now.eo != r.eo) return 1;
    if (empty && !*insert) {
        int x = r.sn, p = r.so;
        if (!jd_edit_step(host,&x,&p,key == '\b')) return 1;
        if (key == '\b') {
            r.sn = r.en = x;
            r.so = p;
            r.eo = p;
            jd_edit_step(host,&r.en,&r.eo,0);
        } else {
            r.sn = r.en = x;
            r.so = r.eo = p;
            jd_edit_step(host,&r.sn,&r.so,1);
        }
    }
    if (jd_edit_replace(host,r,insert)) jd_edit_event(host,0,type,data);
    return 1;
}
