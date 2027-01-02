#pragma once
/* Parent-side Window proxies. Blank documents preserve the existing
   synchronous DOM access. Child code runs in a different JS context and
   communicates by copied messages (jsframerealm.h). */

static jstr *jd_k_fwin, *jd_k_fdoc, *jd_k_floaded;
static jstr *jf_owner, *jf_buffer, *jf_markup, *jf_view_host;
static void jd_attach_frame_view(jobj *w, jobj *el, jobj *doc);

#include "jsframerealm.h"

/* The globals a frame's window answers with the page's own. */
static const char *const JD_FRAME_GLOBALS[] = {
    "Object", "Array", "Function", "String", "Number", "Boolean", "Symbol", "BigInt", "JSON", "Math",
    "Date", "RegExp", "Error", "TypeError", "RangeError", "SyntaxError", "ReferenceError", "Promise",
    "Map", "Set", "WeakMap", "WeakSet", "ArrayBuffer", "DataView", "Uint8Array", "Int32Array",
    "Float64Array", "Reflect", "Proxy", "Intl", "console", "navigator", "performance", "screen",
    "setTimeout", "clearTimeout", "setInterval", "clearInterval", "requestAnimationFrame",
    "cancelAnimationFrame", "queueMicrotask", "encodeURIComponent", "decodeURIComponent",
    "encodeURI", "decodeURI", "escape", "unescape", "parseInt", "parseFloat", "isNaN", "isFinite",
    "Node", "Element", "HTMLElement", "Document", "Event", "CustomEvent", "MutationObserver",
    "XMLHttpRequest", "fetch", "atob", "btoa", "getComputedStyle", "Image", "URL",
    "URLSearchParams", "TextEncoder", "TextDecoder", "Blob", "FileReader", "crypto", 0
};

/* Whether a frame is the page's own origin, by where it says it comes from. */
static int jd_frame_own(int x) {
    if (!jf_allows(x,"allow-same-origin")) return 0;
    if (jd_attr(x, "srcdoc")) return 1;
    jframe *f=jf_get(x);
    if (f && f->mirror>0 && !f->opaque) return 1;
    const char *src = jd_attr(x, "src");
    while (src && *src == ' ') src++;
    return !src || !*src || w_same_fold(src, "about:blank") || w_same_fold(src, "about:srcdoc")
           || w_starts_fold(src, "javascript:");
}

/* The active document and its window must still belong to each other.
   Retained references cannot follow a later navigation or a sandbox change.
   A parsed document without a browsing context has no defaultView. */
static int jd_view_element(jval receiver,jstr *key) {
    if (!js_is_obj(receiver)) return -1;
    jval el=jd_kept(receiver.obj,jf_view_host);
    if (!js_is_obj(el)) return -1;
    jval current=jd_kept(el.obj,key);
    if (!js_is_obj(current) || current.obj!=receiver.obj) return -1;
    int x=jd_node_of(el);
    return x>=0 && jd_connected_deep(x) && jd_frame_own(x) ? x : -1;
}

static jval jd_inert_view(jval doc) {
    int x=jd_view_element(doc,jd_k_fdoc);
    jval win=x>=0 ? jd_kept(jd_wrap[x],jd_k_fwin) : js_undef();
    return js_is_obj(win) ? win : js_null();
}

static jval jd_child_dimension(jval t,int axis) {
    int node=jd_view_element(t,jd_k_fwin);
    if (node<0) return js_undef();
    int x,y,w,h;
    if (!jd_box(node,&x,&y,&w,&h)) return js_num(0);
    return js_num(axis ? h : w);
}
static jval nat_child_w(jctx *J,jval t,jval *a,int n) {
    (void)J; (void)a; (void)n;
    return jd_child_dimension(t,0);
}
static jval nat_child_h(jctx *J,jval t,jval *a,int n) {
    (void)J; (void)a; (void)n;
    return jd_child_dimension(t,1);
}
static jval nat_child_y(jctx *J,jval t,jval *a,int n) {
    (void)J; (void)a; (void)n;
    int node=jd_view_element(t,jd_k_fwin);
    if (node<0) return js_undef();
    jframe *f=jf_get(node);
    return js_num(f ? f->scroll_y : 0);
}

static void jd_attach_frame_view(jobj *w, jobj *el, jobj *doc) {
    if (!w || !el || !doc) return;
    /* A network mirror can identify its own window without acquiring
       the write stream kept by a blank document. */
    jd_keep(doc,jf_view_host,js_from_obj(el));
    if (js_is_obj(jd_kept(w,jf_view_host))) return;
    jd_keep(w,jf_view_host,js_from_obj(el));
    jd_accessor(&jd_J,w,"innerWidth",nat_child_w,0);
    jd_accessor(&jd_J,w,"innerHeight",nat_child_h,0);
    jd_accessor(&jd_J,w,"scrollY",nat_child_y,0);
    jd_accessor(&jd_J,w,"pageYOffset",nat_child_y,0);
}

/* The frame's document: made once, with the srcdoc's markup when it has one. */
static jval jd_frame_document(jctx *J, jobj *el, int x) {
    jval kept = jd_kept(el, jd_k_fdoc);
    if (kept.t == JS_OBJ) return kept;
    jval doc = js_null();
    const char *srcdoc = jd_attr(x, "srcdoc");
    if (srcdoc) {
        jval args[2] = { js_from_str(js_str(J, srcdoc)), js_from_str(js_str(J, "text/html")) };
        doc = nat_parser_parse(J, js_undef(), args, 2);
        if (J->sig != JS_OK) { J->sig = JS_OK; doc = js_null(); }
    } else {
        int d = jd_new_document("about:blank", 1);
        if (d >= 0) doc = jd_el_value(J, d);
    }
    if (doc.t == JS_OBJ) {
        jd_keep(el,jd_k_fdoc,doc);
        jd_keep(doc.obj,jf_owner,js_from_obj(el));
    }
    return doc;
}

static jval jd_frame_window(jctx *J, jobj *el, int x) {
    jval kept = jd_kept(el, jd_k_fwin);
    if (kept.t == JS_OBJ) return kept;
    jobj *w = js_object_with(J, JO_PLAIN, jd_p[JI_EVENTTARGET]);
    if (!w) return js_null();
    jval me = js_from_obj(w), page = jd_J.global_obj ? js_from_obj(jd_J.global_obj) : js_null();
    int own = jd_frame_own(x);
    js_set(J, w, "window", me);
    js_set(J, w, "self", me);
    js_set(J, w, "frames", me);
    js_set(J, w, "parent", page);
    js_set(J, w, "top", page);
    js_set(J, w, "opener", js_null());
    js_set(J, w, "closed", js_bool(0));
    js_set(J, w, "length", js_num(0));
    js_set(J, w, "frameElement", own ? js_from_obj(el) : js_null());
    const char *name = jd_attr(x, "name");
    js_set(J, w, "name", js_from_str(js_str(J, name ? name : "")));
    jobj *postm = js_native(J, "postMessage", nat_frame_post);
    if (postm) js_set(J, w, "postMessage", js_from_obj(postm));
    if (own) {
        jobj *loc = js_object_with(J, JO_PLAIN, 0);
        if (loc) {
            js_set(J, loc, "href", js_from_str(js_str(J, jd_attr(x, "srcdoc") ? "about:srcdoc" : "about:blank")));
            js_set(J, w, "location", js_from_obj(loc));
        }
        for (int i = 0; JD_FRAME_GLOBALS[i]; i++) {
            jval v = page.t == JS_OBJ ? js_get(J, page, js_str(J, JD_FRAME_GLOBALS[i])) : js_undef();
            if (J->sig != JS_OK) { J->sig = JS_OK; continue; }
            if (v.t != JS_UNDEF) js_set(J, w, JD_FRAME_GLOBALS[i], v);
        }
        /* And every interface the page has, the globals named with a capital:
           Osano makes a frame to take Document, Element, HTMLScriptElement,
           Navigator, Storage and the rest from, as no script has patched them,
           and stopped on finding no HTMLScriptElement there (TED's pages). */
        for (jprop *p = jd_J.global_obj ? jd_J.global_obj->ofirst : 0; p; p = p->onext) {
            if (!p->key || !p->key->len || js_is_sym_key(p->key) || p->v.t == JS_ACC) continue;
            if (p->key->s[0] < 'A' || p->key->s[0] > 'Z' || js_find(w, p->key)) continue;
            js_set_prop(J, w, p->key, p->v);
        }
        jval doc=jd_frame_document(J,el,x);
        js_set(J,w,"document",doc);
        if (js_is_obj(doc)) jd_attach_frame_view(w,el,doc.obj);
    }
    jd_keep(el, jd_k_fwin, me);
    return me;
}

/* Only an iframe in the page has a window or a document, as in a browser. */
static jval nat_frame_window_get(jctx *J, jval t, jval *a, int n) {
    (void)a; (void)n;
    int x = jd_node_of(t);
    if (x < 0 || !js_is_obj(t) || !jd_connected_deep(x)) return js_null();
    return jd_frame_window(J, t.obj, x);
}

static jval nat_frame_document_get(jctx *J, jval t, jval *a, int n) {
    (void)a; (void)n;
    int x = jd_node_of(t);
    if (x < 0 || !js_is_obj(t) || !jd_connected_deep(x) || !jd_frame_own(x)) return js_null();
    jd_frame_window(J, t.obj, x);
    return jd_frame_document(J, t.obj, x);
}

/* load, to the frame's window and then to the element, once. */
static void jd_frame_load(int x) {
    jval el = jd_el_value(&jd_J, x);
    if (!js_is_obj(el) || jd_kept(el.obj, jd_k_floaded).t != JS_UNDEF) return;
    jd_keep(el.obj, jd_k_floaded, js_bool(1));
    jval w = jd_frame_window(&jd_J, el.obj, x);
    if (js_is_obj(w) && jf_start(x,w.obj)) return;
    jd_frame_ready(x);
}

static void jd_frame_ready(int x) {
    jval el=jd_el_value(&jd_J,x);
    if (!js_is_obj(el) || !jd_connected_deep(x)) return;
    jval w=jd_kept(el.obj,jd_k_fwin);
    jobj *ev = jd_new_event(0, "load", 0, 0);
    if (ev && w.t == JS_OBJ) {
        js_set(&jd_J, ev, "isTrusted", js_bool(1));
        jd_dispatch_to(ev, w, w);
    }
    jd_fire_simple(x, "load", 0, 0);
}

static void jd_frame_load_due(jval arg) {
    int x = jd_node_of(arg);
    if (x >= 0 && jd_connected_deep(x)) jd_frame_load(x);
}

/* Never release another context inside a message getter or callback.
   Mark the old document now and reclaim it before the next timer pass. */
static void jd_frame_changed(int x, const char *name) {
    if (!w_same_fold(name,"src") && !w_same_fold(name,"srcdoc") && !w_same_fold(name,"sandbox")) return;
    jframe *f=jf_get(x);
    if (f) f->stale=1;
    jobj *el=jd_wrap ? jd_wrap[x] : 0;
    if (!el) return;
    jd_keep(el,jd_k_floaded,js_undef());
    jd_keep(el,jd_k_fwin,js_undef());
    jd_keep(el,jd_k_fdoc,js_undef());
    jd_keep(el,jf_markup,js_undef());
    if (jd_connected_deep(x)) jd_later_native(jd_frame_load_due,js_from_obj(el),1);
}

static jval jf_stream(jctx *J,jval t,jval *a,int n,int op) {
    jval owner=jd_kept(t.obj,jf_owner);
    int x=jd_node_of(owner);
    if (x<0 || !js_is_obj(owner) || !jd_connected_deep(x) || !jd_frame_own(x)) return js_undef();
    jval current=jd_kept(owner.obj,jd_k_fdoc);
    if (!js_is_obj(current) || current.obj!=t.obj) return js_undef();
    jval old=jd_kept(t.obj,jf_buffer);
    if (!op) {
        jd_keep(t.obj,jf_buffer,jd_str(""));
        return t;
    }
    if (op!=3) {
        jstr *text=old.t==JS_STR ? old.str : js_str(J,"");
        for (int i=0;i<n && text;i++) {
            jstr *part=js_to_str(J,a[i]);
            if (!part || J->sig!=JS_OK || part->len>JF_BYTES-text->len) return js_undef();
            text=js_concat(J,text,part);
        }
        if (op==2 && text && text->len<JF_BYTES) text=js_concat(J,text,js_str(J,"\n"));
        if (text) jd_keep(t.obj,jf_buffer,js_from_str(text));
        return js_undef();
    }
    if (old.t!=JS_STR) return js_undef();
    jd_keep(t.obj,jf_buffer,js_undef());
    int body=jd_inert_part(jd_inert_of(t),T_BODY);
    if (body>=0) jd_set_inner(body,old.str->s,old.str->len);
    jd_keep(owner.obj,jf_markup,old);
    jd_keep(owner.obj,jd_k_floaded,js_undef());
    jframe *f=jf_get(x);
    if (f) f->stale=1;
    jd_later_native(jd_frame_load_due,owner,1);
    return js_undef();
}

/* Each iframe in what was just put in the page, told load on the next pass. */
static void jd_frames_inserted(int top) {
    for (int i = top; i >= 0; i = jd_frame_next(i, top))
        if (jd_doc->nodes[i].kind == DN_ELEMENT && jd_doc->nodes[i].tag == T_IFRAME)
            jd_later_native(jd_frame_load_due, jd_el_value(&jd_J, i), 1);
}

/* And the ones the page was written with, before the page's own load. */
static void jd_frames_loaded(void) {
    int root = jd_doc->root;
    for (int i = root; i >= 0; i = jd_frame_next(i, root))
        if (jd_doc->nodes[i].kind == DN_ELEMENT && jd_doc->nodes[i].tag == T_IFRAME && jd_connected_deep(i))
            jd_frame_load(i);
}

static void jd_setup_frames(jctx *J) {
    jf_view_host=js_sym_new(J,"frame view",10);
    jf_owner=js_sym_new(J,"frame owner",11);
    jf_buffer=js_sym_new(J,"frame stream",12);
    jf_markup=js_sym_new(J,"frame input",11);
    jd_k_fwin = js_sym_new(J, "frame window", 12);
    jd_k_fdoc = js_sym_new(J, "frame document", 14);
    jd_k_floaded = js_sym_new(J, "frame loaded", 12);
}
