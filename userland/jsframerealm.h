#pragma once
#include "tface.h"
/* One level of embedded documents. Each scripted frame gets a fresh JS
   heap, global object, event queue and prototypes. Neither DOM pointers nor
   JS objects cross the boundary. Reuse worker timers and structured clone. */
#define JF_MAX 4
#define JF_PREVIEWS 4
#define JF_NESTED_BYTES 65536
#define JF_NESTED_LOADS (2*JF_PREVIEWS)
#define JF_SCRIPTS 24
#define JF_BYTES (512*1024)
#define JF_PICTURES 8

/* Positions in the child's arena identify the source used for a request.
   A detached or replaced image must never receive an old response. */
typedef struct {
    int node, source, complete;
    int natural_w, natural_h, w, h;
    u8 *rgb, *alpha;
} jf_picture;

/* Local border box from the last completed child layout. No pointers
   into the renderer or the parent document enter the child JS heap. */
typedef struct {
    int x,y,w,h;
    short pt,pr,pb,pl;
    u8 bt,br,bb,bl;
    int kind,face;
} jf_box;
/* Only allocate storage when focus, a selection or an assignment needs
   it. The default attribute or child text cannot expose edits
   through markup, attribute selectors or the parent's document mirror. */
#define JF_FIELDS 64
#define JF_FIELD_CAP 1024
typedef struct {
    int node, dirty, cursor, anchor, first;
    char text[JF_FIELD_CAP];
} jf_field;

typedef struct {
    ddoc *tree;
    int mapped, el, slot, request, stale, opaque, revision, mirror;
    unsigned serial;
    int parser_end, cursor, scripts, files, bytes, external, cpu;
    int scriptable, nsheets, sheet_at[4];
    int phase, active_script, requested_script;
    int deferred[JF_SCRIPTS], ndeferred, next_deferred;
    char *sheets[4];
    jf_picture images[JF_PICTURES];
    int nimages, image_cursor, resource_due, dom_ready;
    jobj *proxy;
    jval click, notify;
    char url[URL_TEXT], origin[URL_TEXT], parent[URL_TEXT];
    void *paint, *scene;
    /* Keep a bounded history of nested navigations, including failures.
       Reflow may discard the rasters without fetching these pages again. */
    struct { int node, block_embeds; char *html; } nested[JF_NESTED_LOADS];
    int nnested, nested_cursor;
    /* Passive rasters belong to one parent layout. */
    struct { int node; void *paint; } previews[JF_PREVIEWS];
    int npreviews, preview_pixels, preview_extra;
    int content_h, scroll_y, scroll_pending, scroll_event, scroll_node, scroll_align;
    char refpol[128];
    int waiting, inline_only;
    int unavailable;  /* browser UI only, never returned to the embedding script */
    jf_box *boxes;
    int nboxes, width, height;
    int watching, size_due, resized;
    int focus, nchoices;          /* local element index, zero for the document */
    jf_field *fields[JF_FIELDS];
    int nfields, edited, refresh, interacting;
    char initial[JF_FIELD_CAP];
    dom_choice choices[8];       /* nested cancelable checkbox/radio activation */
} jframe;
static jframe jf_list[JF_MAX];
static unsigned jf_seq;
static int jf_repaint;
static int (*jf_picture_take)(jframe *f,jf_picture *pic,const char *data,int len);

static int jf_picture_current(const jframe *f,const jf_picture *pic) {
    const ddoc *d=f->tree;
    return d && pic->source>=0 && pic->node>=0 && pic->node<d->count &&
           dom_attr(d,pic->node,"src")==d->arena+pic->source;
}

static const jf_picture *jf_picture_of(const jframe *f,int node) {
    for (int k=0;k<f->nimages;k++)
        if (f->images[k].node==node && jf_picture_current(f,&f->images[k])) return &f->images[k];
    return 0;
}
static char jf_policy[4096];
static int jf_restrict;

static int jf_clean_headers(const char *head,int len) {
    for (int i=0;i<len;i++) {
        if (!head[i] || (head[i]=='\r' && (i+1==len || head[i+1]!='\n'))) return 0;
        if (head[i]=='\n' && i+1<len && (head[i+1]==' ' || head[i+1]=='\t')) return 0;
    }
    return 1;
}

static void jf_policy_from(const char *head, int len) {
    char second[4];
    jf_policy[0]=0;
    jf_restrict=head && wh_header(head,len,"content-security-policy",jf_policy,sizeof(jf_policy));
    if (!jf_restrict) return;
    /* Multiple independent policies require intersection. A truncated
       or compound source list must never be interpreted as a grant. */
    if (!jf_clean_headers(head,len) || w_len(jf_policy)==(int)sizeof(jf_policy)-1 ||
        wh_header_nth(head,len,"content-security-policy",second,sizeof(second),1))
        jf_restrict=2;
    for (const char *p=jf_policy;*p;p++) if (*p==',') jf_restrict=2;
}

/* frame-ancestors concerns who can embed the creator. It does not
   restrict scripts in the creator's written documents. On HTTPS the
   separate child resource checks already exclude all insecure loads.
   Leave compound policies and directives we cannot enforce closed. */
enum {
    JF_ANCESTORS=1, JF_UPGRADE=2, JF_NO_OBJECT=4, JF_SELF_BASE=8
};

static int jf_ancestor_policy(const char *p,int nested) {
    for (const char *a=p;*a;a++) if (*a==',') return 0;
    int seen=0;
    while (*p) {
        while (*p && (css_space(*p) || *p==';')) p++;
        if (!*p) break;
        const char *name=p;
        while (*p && !css_space(*p) && *p!=';') p++;
        int n=p-name;
        while (*p && css_space(*p)) p++;
        if (n==15 && w_starts_fold(name,"frame-ancestors")) {
            if ((seen&JF_ANCESTORS) || !*p || *p==';') return 0;
            seen|=JF_ANCESTORS;
            /* For a passive nested response every ancestor and the final
               response have already matched the very same HTTP(S) origin.
               Require an explicit source covering that origin. */
            int self=0;
            while (*p && *p!=';') {
                const char *start=p;
                while (*p && !css_space(*p) && *p!=';') p++;
                if ((p-start==6 && w_starts_fold(start,"'self'")) ||
                    (p-start==1 && *start=='*')) self=1;
                else if (nested && *start=='\'') return 0;
                while (*p && css_space(*p)) p++;
            }
            if (nested && !self) return 0;
        } else if (nested && ((n==10 && w_starts_fold(name,"object-src")) ||
                              (n==8 && w_starts_fold(name,"base-uri")))) {
            /* Only passive responses. The renderer also rejects base,
               embed and object elements before painting this subset. */
            int flag=n==10 ? JF_NO_OBJECT : JF_SELF_BASE;
            if ((seen&flag) || !w_starts_fold(p,flag==JF_NO_OBJECT ? "'none'" : "'self'")) return 0;
            seen|=flag;
            p+=6;
            while (*p && css_space(*p)) p++;
            if (*p && *p!=';') return 0;
        } else if (n==25 && w_starts_fold(name,"upgrade-insecure-requests")) {
            if ((seen&JF_UPGRADE) || (*p && *p!=';') || !w_starts_fold(jd_address,"https://")) return 0;
            seen|=JF_UPGRADE;
        } else return 0;
    }
    return seen;
}

/* Each policy on a passive response must independently allow embedding.
   Accumulate the remaining obligations across headers. These previews
   never start scripts or request resources. Require explicit ancestor
   permission before handling restrictions on base URLs and objects. */
static int jf_preview_rules(const char *head,int len) {
    if (!head || !jf_clean_headers(head,len)) return -1;
    char value[1536];
    int rules=0;
    for (int n=0;wh_header_nth(head,len,"content-security-policy",value,sizeof(value),n);n++) {
        if (n>=4 || w_len(value)==(int)sizeof(value)-1) return -1;
        int policy=jf_ancestor_policy(value,1);
        if (!policy) return -1;
        rules|=policy;
    }
    if ((rules&(JF_NO_OBJECT|JF_SELF_BASE)) && !(rules&JF_ANCESTORS)) return -1;
    return rules;
}

static int jf_creator_allows_inline(void) {
    return !jf_restrict || (jf_restrict==1 && jf_ancestor_policy(jf_policy,0));
}

static int jf_meta_policy(const ddoc *d) {
    if (!d) return 0;
    for (int i=0;i<d->count;i++) if (d->nodes[i].tag==T_META) {
        const char *v=dom_attr(d,i,"http-equiv");
        if (v && w_same_fold(v,"content-security-policy")) return 1;
    }
    return 0;
}

/* Match the DNS host form of a frame source. A bare name uses the
   protected page's scheme. A leading wildcard requires a whole subdomain,
   never the apex. Use parsed hosts only, not a suffix of the original URL.
   Source paths and non-DNS patterns are deliberately unsupported here. */
static int jf_dns_name(const char *p, int len) {
    if (len<=0 || len>253) return 0;
    int part=0, numeric=1;
    for (int i=0;i<len;i++) {
        char c=p[i];
        if (c=='.') {
            if (!part || p[i-1]=='-') return 0;
            part=0; numeric=1;
            continue;
        }
        if ((c>='a' && c<='z') || (c>='A' && c<='Z')) numeric=0;
        else if (c=='-') { if (!part) return 0; numeric=0; }
        else if (c<'0' || c>'9') return 0;
        if (++part>63) return 0;
    }
    return part && !numeric && p[len-1]!='-';
}

static int jf_host_source(const char *p, int len, const jurl *url, const char *self) {
    int secure=w_same(url->scheme,"https");
    if (!secure && !w_same(url->scheme,"http")) return 0;
    if (len>=8 && w_starts_fold(p,"https://")) {
        if (!secure) return 0;
        p+=8; len-=8;
    } else if (len>=7 && w_starts_fold(p,"http://")) {
        p+=7; len-=7;
    } else if (!w_starts_fold(self,"http://") && !(secure && w_starts_fold(self,"https://"))) return 0;
    int wildcard=len>2 && p[0]=='*' && p[1]=='.';
    if (wildcard) { p+=2; len-=2; }
    int n=0;
    while (n<len && p[n]!=':') n++;
    int h=w_len(url->host);
    if (!jf_dns_name(p,n) || !jf_dns_name(url->host,h)) return 0;
    if (wildcard ? h<=n+1 || url->host[h-n-1]!='.' : h!=n) return 0;
    if (!w_starts_fold(p,url->host+h-n)) return 0;
    if (n==len) return url->port<0;
    if (++n==len) return 0;
    if (n+1==len && p[n]=='*') return 1;
    int port=0;
    for (;n<len;n++) {
        if (p[n]<'0' || p[n]>'9') return 0;
        port=port*10+p[n]-'0';
        if (port>65535) return 0;
    }
    return port==(url->port>=0 ? url->port : ju_default_port(url->scheme));
}

/* Use the most specific source list. Unrecognised sources grant nothing. */
static int jf_permits(const char *address) {
    if (!jf_restrict) return 1;
    if (jf_restrict>1) return 0;
    const char *p=jf_policy,*list=0;
    int rank=0;
    while (*p) {
        while (*p && ((u8)*p<=32 || *p==';')) p++;
        const char *start=p;
        while ((u8)*p>32 && *p!=';') p++;
        int len=p-start;
        int k=len==9 && w_starts_fold(start,"frame-src") ? 3 :
              len==9 && w_starts_fold(start,"child-src") ? 2 :
              len==11 && w_starts_fold(start,"default-src") ? 1 : 0;
        if (k>rank) {rank=k;list=p;}
        while (*p && *p!=';') p++;
    }
    if (!list) return 1;
    jurl *url=(jurl *)malloc(sizeof(jurl));
    if (!url || !ju_parse(address,0,url)) { free(url);return 0; }
    jstr *dest=ju_origin(&jd_J,url), *self=jd_page_origin(&jd_J);
    if (!dest || !self || js_str_is(dest,"null")) { free(url); return 0; }
    int permitted=0;
    p=list;
    while (*p && *p!=';') {
        while (*p && (u8)*p<=32) p++;
        const char *start=p;
        while ((u8)*p>32 && *p!=';') p++;
        int len=p-start;
        if ((len==1 && *start=='*') ||
            (len==6 && w_starts_fold(start,"'self'") && js_str_eq(self,dest)) ||
            (len==6 && w_starts_fold(start,"https:") && w_starts_fold(dest->s,"https:")) ||
            (len==5 && w_starts_fold(start,"http:") && w_starts_fold(dest->s,"http:")) ||
            (len==(int)dest->len && w_starts_fold(start,dest->s)) ||
            jf_host_source(start,len,url,self->s)) {
            permitted=1;
            break;
        }
    }
    free(url);
    return permitted;
}
static jd_ask_poll_fn jf_ask_poll;
static int (*jf_fetch_start)(jframe *f,const char *url,int kind,int node,int max);
static int (*jf_player)(const ddoc *, int);
static void jd_frame_ready(int x);

static jframe *jf_get(int el) {
    for (int i=0;i<JF_MAX;i++)
        if (jf_list[i].serial && !jf_list[i].stale && jf_list[i].el==el) return &jf_list[i];
    return 0;
}
static jframe *jf_realm(jctx *J) {
    int slot=jw_slot_of(J);
    if (slot<0) return 0;
    for (int i=0;i<JF_MAX;i++)
        if (jf_list[i].serial && jf_list[i].slot==slot && !jf_list[i].stale) return &jf_list[i];
    return 0;
}
static void jf_clear_previews(jframe *f) {
    for (int i=0;i<f->npreviews;i++) free(f->previews[i].paint);
    f->npreviews=f->preview_pixels=f->preview_extra=0;
}

static void jf_drop(jframe *f) {
    if (!f->serial) return;
    if (f->request && jd_ask_end) jd_ask_end(f->request-1);
    if (f->slot>=0) {
        jw_ended[f->slot]=jw[f->slot].gen;
        jw_free_slot(f->slot);
    }
    for (int i=0;i<f->nnested;i++) free(f->nested[i].html);
    if (f->mapped) unmap(f->tree,sizeof(ddoc));
    else free(f->tree);
    for (int i=0;i<f->nsheets;i++) free(f->sheets[i]);
    for (int i=0;i<f->nimages;i++) {
        free(f->images[i].rgb);
        free(f->images[i].alpha);
    }
    for (int i=0;i<f->nfields;i++) free(f->fields[i]);
    jf_clear_previews(f);
    free(f->paint);
    free(f->scene);
    free(f->boxes);
    memset(f,0,sizeof(*f));
}
static void jf_close_all(void) {
    for (int i=0;i<JF_MAX;i++) jf_drop(&jf_list[i]);
    jf_repaint=0;
}
static void jd_frame_sweep(void) {
    for (int i=0;i<JF_MAX;i++) {
        jframe *f=&jf_list[i];
        if (!f->serial) continue;
        if (!f->stale && !jd_connected_deep(f->el)) {
            jobj *el=jd_wrap[f->el];
            jd_keep(el,jd_k_floaded,js_undef());
            jd_keep(el,jd_k_fwin,js_undef());
            jd_keep(el,jd_k_fdoc,js_undef());
            f->stale=1;
        }
        if (f->stale) jf_drop(f);
    }
}
static int jf_allows(int x, const char *token) {
    const char *p=jd_attr(x,"sandbox");
    if (!p) return 1;
    int n=w_len(token);
    while (*p) {
        while (*p && css_space(*p)) p++;
        const char *a=p;
        while (*p && !css_space(*p)) p++;
        if (p-a==n && w_starts_fold(a,token)) return 1;
    }
    return 0;
}

/* Comparison is against the actual recipient, never a value supplied by
   a document. Opaque origins cannot be addressed by the literal "null". */
static int jf_target(jctx *J, jval to, const char *dst, const char *src, int opaque) {
    if (js_is_obj(to)) to=js_get(J,to,js_str(J,"targetOrigin"));
    if (J->sig!=JS_OK) return 0;
    if (to.t==JS_UNDEF || (to.t==JS_STR && js_str_is(to.str,"/")))
        return !opaque && w_same(dst,src);
    if (to.t!=JS_STR) return 0;
    if (js_str_is(to.str,"*")) return 1;
    if (w_same(dst,"null") || to.str->len>URL_TEXT || (u32)w_len(to.str->s)!=to.str->len) return 0;
    jurl *u=(jurl *)malloc(sizeof(jurl));
    int ok=u && ju_parse(to.str->s,0,u) && js_str_is(ju_origin(J,u),dst);
    free(u);
    return ok;
}
static jval jf_to_parent(jctx *J, jval t, jval *a, int n) {
    (void)t;
    jframe *f=jf_realm(J);
    if (!f || !n || !jf_target(J,js_arg(a,n,1),f->parent,f->origin,f->opaque)) return js_undef();
    jval data=jsc_across(J,&jd_J,a[0]);
    if (J->sig!=JS_OK || jd_J.sig!=JS_OK) return js_undef();
    jobj *job=js_array(&jd_J);
    if (!job) return js_undef();
    js_arr_push(&jd_J,job,js_num(jw_name(f->slot)));
    js_arr_push(&jd_J,job,js_from_obj(jd_J.global_obj));
    js_arr_push(&jd_J,job,data);
    js_arr_push(&jd_J,job,jd_str(f->origin));
    js_arr_push(&jd_J,job,js_from_obj(f->proxy));
    jd_later_native(jw_outbox_due,js_from_obj(job),1);
    return js_undef();
}
static jval nat_frame_post(jctx *J, jval t, jval *a, int n) {
    if (!js_is_obj(t) || !n) return js_undef();
    for (int i=0;i<JF_MAX;i++) {
        jframe *f=&jf_list[i];
        if (!f->serial || f->stale || f->proxy!=t.obj || f->slot<0) continue;
        if (!jf_target(J,js_arg(a,n,1),f->origin,f->parent,f->opaque) || f->stale) break;
        jworker *w=&jw[f->slot];
        if (!w->inbox || w->inbox->len>=64) break;
        jval data=jsc_across(J,w->J,a[0]);
        if (J->sig!=JS_OK || f->stale) break;
        w->J->sig=JS_OK;
        if (jd_later_native(jw_inbox_due,js_num(jw_name(f->slot)),1)) js_arr_push(w->J,w->inbox,data);
        break;
    }
    return js_undef();
}

static int jf_network_ok(const char *url);
/* A written document or srcdoc can inherit its creator's HTTP(S)
   address for relative links. Never infer this for an opaque frame or a
   navigated child. Other origin and policy checks still apply. */
static const char *jf_nested_base(jframe *f) {
    if (jf_network_ok(f->url)) return f->url;
    if (f->opaque || (!w_same(f->url,"about:blank") && !w_same(f->url,"about:srcdoc")) ||
        !jf_network_ok(jd_address) || !w_same(jd_base(),jd_address)) return 0;
    return jd_address;
}

static void jf_resource_due(jval arg);
static void jf_resources_changed(jframe *f) {
    if (!f->dom_ready || f->inline_only) return;
    if ((!jf_picture_take || f->nimages>=JF_PICTURES) &&
        (f->nnested>=JF_NESTED_LOADS || f->opaque || !jf_creator_allows_inline() ||
         !w_same(f->origin,f->parent) || !jf_nested_base(f))) return;
    /* Coalesce edits. The in-flight response or the initial parser loop
       will resume the scan if either is still running. */
    f->image_cursor=f->nested_cursor=0;
    if (f->phase==2 && !f->request && !f->resource_due)
        f->resource_due=jd_later_native(jf_resource_due,js_num(f->serial),1);
}

/* Attribute writes can reuse the same arena address. Invalidate by
   node on each real navigation, even if the new URL is the same length.
   A reply in flight still owns its slot, but can no longer publish it. */
static int jf_nested_attr(const char *key) {
    return w_same_fold(key,"src") || w_same_fold(key,"srcdoc") || w_same_fold(key,"sandbox") ||
           w_same_fold(key,"csp") || w_same_fold(key,"credentialless") || w_same_fold(key,"integrity");
}
static void jf_nested_forget(jframe *f,int node) {
    for (int i=0;i<f->nnested;i++) if (f->nested[i].node==node) {
        free(f->nested[i].html);
        f->nested[i].html=0;
        f->nested[i].node=-1;
    }
    jf_resources_changed(f);
}

static void jf_picture_forget(jframe *f,int node) {
    for (int i=0;i<f->nimages;i++) {
        jf_picture *img=&f->images[i];
        if (img->node!=node) continue;
        img->source=-1;
        free(img->rgb); img->rgb=0;
        free(img->alpha); img->alpha=0;
    }
}

/* Parse into a detached node first. Roll back the new nodes and strings
   on overflow, leaving both the old content and cached node handles intact.
   New scripts lie past parser_end and are never queued by jf_run. */
static jval jf_markup_edit(jctx *J, jframe *f, int el, const char *where, jstr *html) {
    ddoc *d=f->tree;
    if (d->nodes[el].kind!=DN_ELEMENT) return jd_illegal(J);
    int inner=w_same(where,"inner"), outer=w_same(where,"outer");
    int parent=el, before=-1;
    if (outer || w_same(where,"beforebegin") || w_same(where,"afterend")) {
        parent=d->nodes[el].parent;
        if (parent<0) {
            if (el==d->root) return js_throw_dom(J,"NoModificationAllowedError","cannot replace the document root");
            return js_undef();
        }
        before=w_same(where,"afterend") ? d->nodes[el].next : el;
    } else if (w_same(where,"afterbegin")) before=d->nodes[el].first;
    else if (!inner && !w_same(where,"beforeend"))
        return js_throw_dom(J,"SyntaxError","unknown markup position");

    int count=d->count, used=d->used, attrs=d->nattrs, over=d->overflowed;
    int head=d->head, body=d->body, title=d->title, standards=d->standards;
    int tag=d->nodes[el].tag, temp=-1;
    if (html->len) {
        if (html->len>JF_BYTES || count>=8192 || used>JF_BYTES*2)
            return js_throw(J,JS_ERR_RANGE,"frame markup limit",J->error_line);
        temp=dom_new(d,DN_ELEMENT,T_OTHER);
        if (temp<0) return js_throw(J,JS_ERR_RANGE,"frame node limit",J->error_line);
        if (inner && jd_raw_text(d,el)) dom_set_text(d,temp,html->s,(int)html->len);
        else if (inner && (tag==T_TITLE || tag==T_TEXTAREA)) {
            dparse p; p.d=d; p.depth=0; p.base=temp;
            int at=dp_text(&p,html->s,(int)html->len,1);
            int text=dom_new(d,DN_TEXT,T_OTHER);
            if (text>=0) {
                d->nodes[text].text=at;
                dom_append(d,temp,text);
            }
        } else dom_parse_into(d,html->s,(int)html->len,temp);
        d->head=head; d->body=body; d->title=title; d->standards=standards;
        if (d->overflowed || d->count>8192 || d->used>JF_BYTES*2) {
            d->count=count; d->used=used; d->nattrs=attrs; d->overflowed=over;
            return js_throw(J,JS_ERR_RANGE,"frame markup limit",J->error_line);
        }
    }
    if (inner) dom_set_text(d,el,"",0);
    while (temp>=0 && d->nodes[temp].first>=0)
        dom_insert_before(d,parent,d->nodes[temp].first,before);
    if (outer) dom_unlink(d,el);
    jf_resources_changed(f);
    f->revision++;
    jd_dirty=1;
    return js_undef();
}

static void jf_size_due(jval arg);

/* Rendering never calls a child script. A single pending job delivers the
   latest measurements, even if the parent repaints several times first. */
static void jf_size_request(jframe *f) {
    if (f->size_due || f->slot<0 || !f->boxes || f->stale || f->cpu>=50) return;
    f->size_due=jd_later_native(jf_size_due,js_num(f->serial),1);
}

/* Child offsets are local to that document. Only a changed position
   queues a scroll event, delivered outside paint like resize. */
static int jf_scroll_to(jframe *f,int y) {
    f->scroll_node=0;
    if (y<0) y=0;
    if (!f->content_h) {
        f->scroll_pending=y;
        return 0;
    }
    int end=f->content_h>f->height ? f->content_h-f->height : 0;
    if (y>end) y=end;
    if (y==f->scroll_y) return 0;
    f->scroll_y=y;
    jf_repaint=1;
    f->scroll_event=1;
    jf_size_request(f);
    return 1;
}

static void jf_reveal(jframe *f,int i,int align) {
    if (!f->content_h) {
        f->scroll_node=i+1;
        f->scroll_align=align;
        return;
    }
    if (i<0 || i>=f->nboxes || !f->boxes[i].kind) return;
    const jf_box *b=f->boxes+i;
    int y=b->y;
    if (align==1) y+=b->h-f->height;
    else if (align==2) y+=(b->h-f->height)/2;
    else if (align==3) {
        int bottom=b->y+b->h, view=f->scroll_y+f->height;
        if ((y>=f->scroll_y && bottom<=view) || (y<=f->scroll_y && bottom>=view)) return;
        if ((y>=f->scroll_y) == (b->h<f->height)) y=bottom-f->height;
    }
    jf_scroll_to(f,y);
}

static inline void jf_scroll_layout(jframe *f,int height,int extent) {
    int first=!f->content_h;
    f->height=height;
    f->content_h=extent>height ? extent : height;
    if (f->scroll_node) jf_reveal(f,f->scroll_node-1,f->scroll_align);
    else jf_scroll_to(f,first ? f->scroll_pending : f->scroll_y);
    f->scroll_pending=f->scroll_node=0;
}

static void jf_measured(jframe *f,jf_box *boxes,int count,int w,int h) {
    int changed=(f->boxes || f->width || f->height) && (w!=f->width || h!=f->height);
    free(f->boxes);
    f->boxes=boxes;
    f->nboxes=count;
    f->width=w;
    f->height=h;
    if (changed) f->resized=1;
    if (f->watching || changed) jf_size_request(f);
}

/* A parser script can ask for its viewport before the first child
   raster exists. Prefer the parent's measured iframe, then its HTML
   dimensions. The first paint corrects estimates and queues resize. */
static int jf_initial_size(const char *s,int fallback) {
    if (!s || !*s) return fallback;
    int size=0;
    for (;*s;s++) {
        if (*s<'0' || *s>'9') return fallback;
        size=size*10+*s-'0';
        if (size>4096) return fallback;
    }
    return size;
}

static jval jf_measure(jctx *J,jframe *f,int i) {
    jf_box empty={0};
    const jf_box *b=i<f->nboxes && dom_contains(f->tree,f->tree->root,i) ? f->boxes+i : &empty;
    jobj *a=js_array(J);
    if (!a) return js_undef();
    int v[]={b->x,b->kind ? b->y-f->scroll_y : 0,b->w,b->h,b->bt+b->bb,b->bl+b->br,b->pt,b->pr,b->pb,b->pl};
    for (int k=0;k<10;k++) js_arr_push(J,a,js_num(v[k]));
    return js_from_obj(a);
}

/* All child operations address only its own tree. Numeric handles are
   bounds checked even though the JS wrappers keep their indices private. */
/* Only local activation is supported. A button never submits to a
   network destination or reaches the parent document's form machinery. */
static int jf_text_input(const ddoc *d,int i) {
    if (i<=0 || i>=d->count) return 0;
    if (d->nodes[i].tag==T_TEXTAREA) return 1;
    if (d->nodes[i].tag!=T_INPUT) return 0;
    const char *t=dom_attr(d,i,"type");
    return !t || !*t || w_same_fold(t,"text") || w_same_fold(t,"search") ||
           w_same_fold(t,"email") || w_same_fold(t,"password") ||
           w_same_fold(t,"url") || w_same_fold(t,"tel");
}

static void jf_redraw(jframe *f) {
    f->refresh=1;
    jf_repaint=1;
}

static const char *jf_default(const ddoc *d,int i) {
    if (d->nodes[i].tag==T_TEXTAREA) return dom_area_text(d,i);
    const char *v=dom_attr(d,i,"value");
    return v ? v : "";
}

static jf_field *jf_editor(jframe *f,int i,int create) {
    for (int k=0;k<f->nfields;k++) if (f->fields[k]->node==i) return f->fields[k];
    if (!create || f->nfields>=JF_FIELDS || !jf_text_input(f->tree,i)) return 0;
    jf_field *e=malloc(sizeof(*e));
    if (!e) return 0;
    memset(e,0,sizeof(*e));
    e->node=i;
    e->anchor=-1;
    f->fields[f->nfields++]=e;
    return e;
}

/* While pristine, follow attribute changes. Never replace an oversized
   value with a truncated copy when the next key is pressed. */
static const char *jf_value(jframe *f,int i) {
    jf_field *e=jf_editor(f,i,0);
    return e && e->dirty ? e->text : jf_default(f->tree,i);
}

static void jf_set_value(jframe *f,int i,const char *v) {
    jf_field *e=jf_editor(f,i,1);
    if (!e || w_len(v)>=JF_FIELD_CAP) return;
    int n=0;
    if (f->tree->nodes[i].tag==T_TEXTAREA) {
        dom_area_lines(e->text,v);
        n=w_len(e->text);
    } else {
        for (;*v;v++) if (*v!='\n' && *v!='\r') e->text[n++]=*v;
        e->text[n]=0;
    }
    e->dirty=1;
    e->anchor=-1;
    e->first=0;
    e->cursor=n;
    jf_redraw(f);
}

static int jf_control(const ddoc *d,int i) {
    for (;i>0;i=d->nodes[i].parent) {
        if (d->nodes[i].tag==T_BUTTON || d->nodes[i].tag==T_SELECT || jf_text_input(d,i)) return i;
        if (d->nodes[i].tag==T_INPUT) {
            const char *type=dom_attr(d,i,"type");
            if (type && (w_same_fold(type,"checkbox") || w_same_fold(type,"radio") ||
                w_same_fold(type,"button") || w_same_fold(type,"submit") ||
                w_same_fold(type,"reset"))) return i;
            return 0;
        }
        if (d->nodes[i].tag==T_A) break;
    }
    return 0;
}

static void jf_change(jframe *f) {
    f->revision++;
    jd_dirty=1;
}
static int jf_focused(jframe *f) {
    ddoc *d=f->tree;
    if (f->focus>0 && (!dom_contains(d,d->root,f->focus) ||
        dom_attr(d,f->focus,"disabled") || jf_control(d,f->focus)!=f->focus)) { f->focus=0; f->edited=0; }
    return f->focus;
}
static void jf_focus(jframe *f,int i) {
    if (i && (!dom_contains(f->tree,f->tree->root,i) || jf_control(f->tree,i)!=i ||
              dom_attr(f->tree,i,"disabled"))) return;
    if (f->focus==i) return;
    f->focus=i;
    f->edited=0;
    f->initial[0]=0;
    if (jf_text_input(f->tree,i)) {
        const char *v=jf_value(f,i);
        jf_field *e=jf_editor(f,i,1);
        if (e && w_len(v)<JF_FIELD_CAP) {
            w_copy(f->initial,JF_FIELD_CAP,v,JF_FIELD_CAP);
            e->cursor=w_len(v);
            e->anchor=-1;
            e->first=0;
        }
    }
    jf_change(f);
}

static int jf_commit_edit(jframe *f,int i) {
    if (!i || f->focus!=i || !f->edited) return 0;
    f->edited=0;
    const char *v=jf_value(f,i);
    if (w_same(v,f->initial)) return 0;
    w_copy(f->initial,JF_FIELD_CAP,v,JF_FIELD_CAP);
    return 1;
}

static int jf_toggle(jframe *f,int i,dom_choice *save) {
    ddoc *d=f->tree;
    if (d->nodes[i].tag!=T_INPUT || dom_attr(d,i,"disabled")) return 0;
    const char *type=dom_attr(d,i,"type");
    int old=dom_checked(d,i);
    if (!type || !(w_same_fold(type,"checkbox") || (!old && w_same_fold(type,"radio")))) return 0;
    dom_choice change=dom_set_checked(d,i,!old);
    if (save) *save=change;
    jf_change(f);
    return 1;
}

/* Only a reference within this document can scroll it. Follow the
   current link after dispatch so cancellation and href edits take effect.
   A hidden target may need a fresh layout before it has a box. */
static const char *jf_fragment(jframe *f,int i) {
    ddoc *d=f->tree;
    if (!dom_contains(d,d->root,i)) return 0;
    while (i>=0 && d->nodes[i].tag!=T_A) i=d->nodes[i].parent;
    if (i<0 || dom_attr(d,i,"download")) return 0;
    const char *href=dom_attr(d,i,"href"), *where=dom_attr(d,i,"target");
    if (!href || *href!='#' || (where && *where && !w_same_fold(where,"_self"))) return 0;
    int el=dom_fragment(d,href);
    d->target=el>=0 ? el+1 : 0;
    if (el==-2) jf_scroll_to(f,0);
    f->scroll_node=d->target;
    f->scroll_align=0;
    jf_change(f);
    return href;
}

static jval jf_dom(jctx *J, jval t, jval *a, int n) {
    (void)t;
    jframe *f=jf_realm(J);
    if (!f || n<2 || a[0].t!=JS_STR || a[1].t!=JS_NUM) return js_null();
    ddoc *d=f->tree;
    if (!(a[1].num>=0 && a[1].num<d->count)) return js_null();
    int i=(int)a[1].num;
    const char *op=a[0].str->s;
    const char *key=n>=3 && a[2].t==JS_STR ? a[2].str->s : "";
    if (w_same(op,"revision")) return js_num(f->revision);
    if (w_same(op,"top")) return js_num(jd_tree_top(d));
    if (w_same(op,"group") && n==5 && a[3].t==JS_STR) {
        int kind=w_same(key,"tags") ? JL_TAG : w_same(key,"classes") ? JL_CLASS :
                 w_same(key,"names") ? JL_NAME : w_same(key,"images") ? JL_IMAGES :
                 w_same(key,"links") ? JL_LINKS : w_same(key,"forms") ? JL_FORMS : JL_SCRIPTS;
        jobj *items=js_array(J);
        if (!items) return js_undef();
        int first=i==d->root && js_to_bool(a[4]) ? jd_tree_top(d) : d->nodes[i].first;
        jstr *want=a[3].str;
        for (int k=first;k>=0 && js_tick(J);k=dom_next(d,k,i)) {
            if (d->nodes[k].kind!=DN_ELEMENT) continue;
            if (kind==JL_CLASS && want->len>64 && !js_charge(J,want->len/64)) break;
            if (jd_collection_match(d,k,kind,want)) js_arr_push(J,items,js_num(k));
            if (J->sig!=JS_OK) break;
        }
        return js_from_obj(items);
    }
    if (w_same(op,"phase")) return js_num(f->phase);
    if (w_same(op,"active")) return js_num(jf_focused(f));
    if (w_same(op,"focus")) { jf_focus(f,i); return js_num(jf_focused(f)); }
    if (w_same(op,"control")) return js_num(jf_control(d,i));
    if (w_same(op,"fragment")) {
        const char *hash=jf_fragment(f,i);
        return hash ? js_from_str(js_str(J,hash)) : js_null();
    }
    if (w_same(op,"editing")) return js_bool(jf_text_input(d,i));
    if (w_same(op,"finish")) return js_bool(jf_commit_edit(f,i));
    if (w_same(op,"value") && jf_text_input(d,i)) {
        if (n>=3) jf_set_value(f,i,key);
        return js_from_str(js_str(J,jf_value(f,i)));
    }
    if (w_same(op,"selection") && jf_text_input(d,i)) {
        jf_field *e=jf_editor(f,i,1);
        const char *v=jf_value(f,i);
        if (!e || w_len(v)>=JF_FIELD_CAP) return js_null();
        if (n>=4 && a[2].t==JS_NUM && a[3].t==JS_NUM) {
            int start=a[2].num>0 ? (a[2].num<JF_FIELD_CAP?(int)a[2].num:JF_FIELD_CAP) : 0;
            int end=a[3].num>0 ? (a[3].num<JF_FIELD_CAP?(int)a[3].num:JF_FIELD_CAP) : 0;
            e->anchor=wt_offset(v,start>end ? end : start,1);
            e->cursor=wt_offset(v,end,1);
            jf_redraw(f);
            return js_undef();
        }
        int p=e->cursor,q=e->anchor<0 ? p : e->anchor;
        int offset=w_same(key,"start") ? (p<q?p:q) : (p>q?p:q);
        return js_num(wt_offset(v,offset,0));
    }
    if (w_same(op,"label")) {
        int id=dom_label_target(d,i);
        return id<0 ? js_null() : js_num(id);
    }
    if (w_same(op,"for") && d->nodes[i].tag==T_LABEL) {
        int id=dom_label_control(d,i);
        return id<0 ? js_null() : js_num(id);
    }
    if (d->nodes[i].tag==T_OPTION) {
        if (w_same(op,"selected")) {
            if (n>2) { dom_set_selected(d,i,js_to_bool(a[2])); jf_change(f); }
            return js_bool(dom_selected(d,i));
        }
        if (w_same(op,"index")) {
            int owner=dom_option_owner(d,i);
            return js_num(owner<0 ? 0 : dom_option_index(d,owner,i));
        }
    }
    if (d->nodes[i].tag==T_SELECT) {
        if (w_same(op,"options") || w_same(op,"selectedOptions")) {
            int filtered=w_same(op,"selectedOptions"),many=dom_attr(d,i,"multiple")!=0;
            int one=filtered && !many ? dom_selected_option(d,i) : -1;
            int index=n>2 && a[2].t==JS_NUM ? js_d_to_i32(a[2].num) : -1,count=0;
            for (int k=i;(k=dom_next_option(d,i,k))>=0 && js_tick(J);) {
                if (filtered && (many ? !dom_option_marked(d,k) : k!=one)) continue;
                if (index==count++) return js_num(k);
            }
            return index<0 ? js_num(count) : js_null();
        }
        if (w_same(op,"index")) {
            if (n>2 && a[2].t==JS_NUM) {
                dom_select_one(d,i,dom_option_at(d,i,js_d_to_i32(a[2].num)));
                jf_change(f);
                return js_undef();
            }
            return js_num(dom_option_index(d,i,dom_selected_option(d,i)));
        }
        if (w_same(op,"choose") && n>2 && a[2].t==JS_STR) {
            int option=-1;
            char *buf=0;
            for (int k=i;(k=dom_next_option(d,i,k))>=0 && js_tick(J);) {
                const char *value=dom_attr(d,k,"value");
                if (!value) {
                    if (!buf) buf=malloc(65536);
                    if (!buf) return js_undef();
                    dom_text_content(d,k,buf,65536);
                    dom_collapse(buf,buf,65536);
                    value=buf;
                }
                if (w_same(value,key)) { option=k; break; }
            }
            free(buf);
            if (J->sig==JS_OK) { dom_select_one(d,i,option); jf_change(f); }
            return js_undef();
        }
    }
    if (w_same(op,"checked") && d->nodes[i].tag==T_INPUT) {
        if (n>=3) {
            dom_set_checked(d,i,js_to_bool(a[2]));
            jf_change(f);
        }
        return js_bool(dom_checked(d,i));
    }
    if (w_same(op,"toggle")) {
        if (f->nchoices>=8 || !jf_toggle(f,i,&f->choices[f->nchoices])) return js_bool(0);
        f->nchoices++;
        return js_bool(1);
    }
    if (w_same(op,"commit") && f->nchoices && f->choices[f->nchoices-1].node==i) {
        dom_choice old=f->choices[--f->nchoices];
        if (n<3 || !js_to_bool(a[2])) {
            dom_cancel_choice(d,old);
            jf_change(f);
            return js_bool(0);
        }
        return js_bool(dom_contains(d,d->root,i));
    }
    if (w_same(op,"image") && d->nodes[i].tag==T_IMG) {
        const jf_picture *pic=jf_picture_of(f,i);
        if (w_same(key,"complete")) {
            const char *src=dom_attr(d,i,"src");
            return js_bool(!src || !*src || (pic && pic->complete));
        }
        return js_num(pic ? (w_same(key,"width") ? pic->natural_w : pic->natural_h) : 0);
    }
    if (w_same(op,"scrollY")) return js_num(f->scroll_y);
    if (w_same(op,"extent")) return js_num(f->content_h);
    if (w_same(op,"scroll") && n>=3 && a[2].t==JS_NUM) {
        double y=a[2].num;
        jf_scroll_to(f,!(y>0) ? 0 : y>0x3fffffff ? 0x3fffffff : (int)y);
        return js_undef();
    }
    if (w_same(op,"reveal") && n>=3 && a[2].t==JS_NUM && dom_contains(d,d->root,i)) {
        jf_reveal(f,i,js_d_to_i32(a[2].num));
        return js_undef();
    }
    if (w_same(op,"measure")) return jf_measure(J,f,i);
    if (w_same(op,"vw") || w_same(op,"vh")) {
        if (!f->boxes && !f->width && !f->height) {
            int x,y;
            if (!jd_box(f->el,&x,&y,&f->width,&f->height)) {
                f->width=jf_initial_size(jd_attr(f->el,"width"),300);
                f->height=jf_initial_size(jd_attr(f->el,"height"),150);
            }
        }
        return js_num(w_same(op,"vw")?f->width:f->height);
    }
    if (w_same(op,"watch")) {
        f->watching=n>=3 && a[2].t==JS_NUM && a[2].num>0;
        if (f->watching) jf_size_request(f);
        return js_undef();
    }
    if (w_same(op,"script"))
        return f->active_script && !J->draining ? js_num(f->active_script-1) : js_null();
    if (w_same(op,"kind")) return js_num(d->nodes[i].kind==DN_ELEMENT ? 1 : d->nodes[i].kind==DN_TEXT ? 3 : 8);
    if (w_same(op,"contains"))
        return js_bool(n>2 && a[2].t==JS_NUM && a[2].num>=0 && a[2].num<d->count &&
                       dom_contains(d,i,(int)a[2].num));
    /* Read the live tree on demand. A cached child list would keep nodes
       that have since been moved, detached or replaced by textContent. */
    if (w_same(op,"children") || w_same(op,"childNodes")) {
        int elements=w_same(op,"children");
        int index=n>2 && a[2].t==JS_NUM ? js_d_to_i32(a[2].num) : -1;
        int count=0;
        for (int k=d->nodes[i].first;k>=0 && js_tick(J);k=d->nodes[k].next) {
            if (elements && d->nodes[k].kind!=DN_ELEMENT) continue;
            if (count++==index) return js_num(k);
        }
        return index<0 ? js_num(count) : js_null();
    }
    if (w_same(op,"edge")) {
        int first=w_same(key,"first"), last=w_same(key,"last");
        int forward=first || w_same(key,"next");
        int k=first?d->nodes[i].first:last?d->nodes[i].last:forward?d->nodes[i].next:d->nodes[i].prev;
        if (n>3 && a[3].t==JS_NUM && a[3].num)
            while (k>=0 && d->nodes[k].kind!=DN_ELEMENT && js_tick(J))
                k=forward ? d->nodes[k].next : d->nodes[k].prev;
        return k<0 ? js_null() : js_num(k);
    }
    if (w_same(op,"parent")) {
        int p=d->nodes[i].parent;
        if (p==d->root && d->nodes[i].tag==T_HTML && i==jd_tree_top(d)) return js_null();
        return p>=0 ? js_num(p) : js_null();
    }
    if (w_same(op,"tag")) return js_from_str(js_str(J,dom_tag_name(d,i)));
    if (w_same(op,"byId")) {
        if (!*key) return js_null();
        for (int k=d->nodes[d->root].first;k>=0;k=dom_next(d,k,d->root)) {
            if (d->nodes[k].kind!=DN_ELEMENT) continue;
            const char *id=dom_attr(d,k,"id");
            if (id && w_same(id,key)) return js_num(k);
        }
        return js_null();
    }
    if (w_same(op,"find") || w_same(op,"all") || w_same(op,"matches") || w_same(op,"closest")) {
        int all=w_same(op,"all"), self=w_same(op,"matches"), up=w_same(op,"closest");
        jobj *matches=all ? js_array(J) : 0;
        if ((all && !matches) || n<3 || a[2].t!=JS_STR) return js_null();
        /* Borrow only the CSS parser's reserved selector space. The root,
           scope and candidate nodes always belong to the child document.
           Do not invoke JS until the borrowed space has been returned. */
        jd_selq q;
        jd_sel_open(&q,a[2].str);
        int found=-1,root=d->root;
        int top=jd_tree_top(d);
        cmatch m={.hover=-1,.focus=0,.scope=i+1};
        int include_root=i==root && n>3 && a[3].t==JS_NUM && a[3].num;
        int first=self || up || include_root ? i : d->nodes[i].first;
        for (int k=first;k>=0 && js_tick(J);k=self ? -1 : up ? d->nodes[k].parent : dom_next(d,k,i)) {
            if (d->nodes[k].kind!=DN_ELEMENT || (k==root && top!=root)) continue;
            int hit=0;
            if (jd_sheet) {
                d->root=top;
                for (int z=0;z<q.n && !hit;z++) hit=css_matches(jd_sheet,d,k,&q.r[z],&m);
                d->root=root;
            } else {
                const char *id=dom_attr(d,k,"id");
                hit=*key=='#' ? id && w_same(id,key+1) : *key=='.' ?
                    dom_has_class(d,k,key+1,w_len(key+1)) : w_same(key,"*") || w_same_fold(dom_tag_name(d,k),key);
            }
            if (hit) {
                found=k;
                if (!all) break;
                js_arr_push(J,matches,js_num(k));
                if (J->sig!=JS_OK) break;
            }
        }
        jd_sel_close(&q);
        if (self) return js_bool(found>=0);
        return all ? js_from_obj(matches) : found<0 ? js_null() : js_num(found);
    }
    if (w_same(op,"html")) {
        jtext text={0};
        jd_tree_html(J,d,i,&text,w_same(key,"outer"));
        return js_from_str(jt_done(J,&text));
    }
    if (w_same(op,"markup") && n==4 && a[3].t==JS_STR)
        return jf_markup_edit(J,f,i,key,a[3].str);
    if (w_same(op,"names")) {
        jobj *arr=js_array(J);
        if (!arr) return js_undef();
        const dnode *node=&d->nodes[i];
        for (int k=0;k<node->attr_n && js_tick(J);k++) {
            const char *name=d->arena+d->attrs[node->attr_at+k].name;
            js_arr_push(J,arr,js_from_str(js_str(J,name)));
            if (J->sig!=JS_OK) break;
        }
        return js_from_obj(arr);
    }
    if (w_same(op,"get")) {
        const char *v=dom_attr(d,i,key);
        return v ? js_from_str(js_str(J,v)) : js_null();
    }
    if (w_same(op,"classes")) {
        jobj *arr=js_array(J);
        if (!arr) return js_undef();
        jd_words words={.s=dom_attr(d,i,"class")};
        const char *word;
        int len;
        while ((word=jd_word_next(&words,&len)) && js_tick(J))
            js_arr_push(J,arr,js_from_str(js_str_n(J,word,len)));
        return js_from_obj(arr);
    }
    if (w_same(op,"style")) {
        char prop[64];
        jd_decl_name(key,w_len(key),prop,sizeof(prop));
        const char *st=dom_attr(d,i,"style");
        if (n<4) return jd_style_read(J,st,prop,0);
        if (!jd_css_known(prop) || a[3].t!=JS_STR || a[3].str->len>=65536 || d->used>JF_BYTES*2)
            return js_undef();
        int imp=n>4 && a[4].t==JS_STR && js_str_is(a[4].str,"important");
        char *value=jd_style_patch(J,st,prop,a[3].str->s,imp);
        if (value && dom_attr_set(d,i,"style",value)) { f->revision++; jd_dirty=1; }
        free(value);
        return js_undef();
    }
    if (w_same(op,"read") || w_same(op,"optionText")) {
        if (d->nodes[i].kind!=DN_ELEMENT)
            return js_from_str(js_str(J,dom_get(d,d->nodes[i].text)));
        char *s=(char *)malloc(65536);
        if (!s) return js_null();
        int len=dom_text_content(d,i,s,65536);
        if (w_same(op,"optionText")) len=dom_collapse(s,s,65536);
        jval v=js_from_str(js_str_n(J,s,len));
        free(s);
        return v;
    }
    if (d->count>=8192 || d->used>JF_BYTES*2) return js_null();
    if (w_same(op,"text") && n>=3 && a[2].t==JS_STR && a[2].str->len<65536) {
        int node=dom_new(d,DN_TEXT,T_OTHER);
        if (node<0) return js_null();
        d->nodes[node].text=dom_str(d,key,w_len(key));
        return js_num(node);
    }
    if (w_same(op,"new")) {
        if (!key[0] || w_len(key)>64) return js_null();
        int el=dom_create_element(d,key,w_len(key));
        return el>=0 ? js_num(el) : js_null();
    }
    if (w_same(op,"append") && n>=3 && a[2].t==JS_NUM && a[2].num>=1 && a[2].num<d->count) {
        int child=(int)a[2].num;
        if (d->nodes[i].kind!=DN_ELEMENT || dom_contains(d,child,i)) return js_null();
        int before=-1;
        if (n>=4 && a[3].t!=JS_NULL) {
            if (a[3].t!=JS_NUM || !(a[3].num>=1 && a[3].num<d->count)) return js_null();
            before=(int)a[3].num;
            if (d->nodes[before].parent!=i) return js_null();
        }
        dom_insert_before(d,i,child,before);
        if (d->nodes[child].kind==DN_ELEMENT) jf_resources_changed(f);
    } else if (w_same(op,"unset") && *key) {
        if (w_same_fold(key,"src") && d->nodes[i].tag==T_IMG) jf_picture_forget(f,i);
        dnode *node=&d->nodes[i];
        int k=0;
        for (;k<node->attr_n;k++)
            if (w_same_fold(d->arena+d->attrs[node->attr_at+k].name,key)) break;
        if (k==node->attr_n) return js_null();
        dom_attr_erase(d,node,k);
        if (node->tag==T_IFRAME && jf_nested_attr(key)) jf_nested_forget(f,i);
    } else if (w_same(op,"detach") && i!=d->root && d->nodes[i].parent>=0) {
        dom_unlink(d,i);
    } else if (w_same(op,"write") && w_len(key)<65536) {
        dom_set_text(d,i,key,w_len(key));
        /* Mirror text on named same-origin elements for a script reading
           contentDocument. Never resolve an id in the parent page itself. */
        const char *id=dom_attr(d,i,"id");
        if (f->mirror>0 && id && *id) {
            for (int k=jd_doc->nodes[f->mirror].first;k>=0;k=dom_next(jd_doc,k,f->mirror)) {
                const char *other=dom_attr(jd_doc,k,"id");
                if (other && w_same(id,other)) {
                    dom_set_text(jd_doc,k,key,w_len(key));
                    jd_touched();
                    break;
                }
            }
        }
    } else if (w_same(op,"set") && *key && n>=4 && a[3].t==JS_STR && a[3].str->len<65536) {
        /* dom_attr_set may reuse the previous arena bytes. */
        const char *old=dom_attr(d,i,key);
        int changed=!old || !w_same(old,a[3].str->s);
        if (dom_attr_set(d,i,key,a[3].str->s) && changed) {
            if (d->nodes[i].tag==T_IMG && w_same_fold(key,"src")) {
                jf_picture_forget(f,i);
                jf_resources_changed(f);
            }
            if (d->nodes[i].tag==T_IFRAME && jf_nested_attr(key)) jf_nested_forget(f,i);
        }
    } else return js_null();
    if (d->nodes[i].tag==T_INPUT && w_same_fold(key,"value")) {
        jf_field *e=jf_editor(f,i,0);
        if (e && !e->dirty) {
            e->cursor=w_len(jf_default(d,i));
            e->anchor=-1;
            e->first=0;
        }
    }
    f->revision++;
    jd_dirty=1;
    return js_bool(1);
}

/* Keep the page-facing proxy separate from this realm's actual Window.
   The dispatch function is held by the embedding code, not by child JS. */
static const char JF_PRELUDE[] =
    "(function(g,dom,send,origin,handlers){"
    "var makeHandler=Function,attempts=0;"
    "var parent={postMessage:send}, cache=Object.create(null), ids=new WeakMap();"
    "g.window=g.self=g.frames=g;g.top=g.parent=parent;g.length=0;g.frameElement=null;g.origin=origin;"
    "g.requestAnimationFrame=function(fn){return setTimeout(function(){fn(performance.now())},16)};"
    "g.cancelAnimationFrame=clearTimeout;"
    /* Each registration belongs to this document. The renderer posts a
       measurement job, never an observer callback on the paint stack. */
    "var watches=[],watchCount=0,roData=new WeakMap();"
    "function rect(x,y,w,h){return {x:x,y:y,left:x,top:y,width:w,height:h,right:x+w,bottom:y+h}}"
    "function dimensions(i){var a=dom('measure',i),w=Math.max(0,a[2]-a[5]),h=Math.max(0,a[3]-a[4]);"
    " return {box:rect(a[0],a[1],a[2],a[3]),cw:w,ch:h,"
    "   content:rect(a[9],a[6],Math.max(0,w-a[9]-a[7]),Math.max(0,h-a[6]-a[8]))}}"
    "function ResizeObserver(cb){if(!new.target||typeof cb!=='function')throw new TypeError('Expected a callback');"
    " roData.set(this,{observer:this,cb:cb,items:[]})}"
    "function watched(o,e){var s=roData.get(o);"
    " if(!s||!ids.has(e)||e.nodeType!==1)throw new TypeError('Expected an element');return s}"
    "function forget(s,i){s.items.splice(i,1);watchCount--;"
    " if(!s.items.length)watches.splice(watches.indexOf(s),1);if(!watchCount)dom('watch',0,0)}"
    "ResizeObserver.prototype.observe=function(e,opts){var s=watched(this,e);"
    " var b=opts&&opts.box!==undefined?String(opts.box):'content-box';"
    " if(b!=='content-box'&&b!=='border-box'&&b!=='device-pixel-content-box')throw new TypeError('Invalid box');"
    " for(var i=0;i<s.items.length;i++)if(s.items[i].target===e){if(s.items[i].box===b)return;forget(s,i);break}"
    " if(watchCount>=256)throw new RangeError('Frame observation limit');"
    " if(!s.items.length)watches.push(s);s.items.push({target:e,box:b,w:0,h:0});"
    " watchCount++;dom('watch',0,watchCount)};"
    "ResizeObserver.prototype.unobserve=function(e){var s=watched(this,e);"
    " for(var i=0;i<s.items.length;i++)if(s.items[i].target===e){forget(s,i);break}};"
    "ResizeObserver.prototype.disconnect=function(){var s=roData.get(this);if(!s)throw new TypeError();"
    " if(s.items.length){watchCount-=s.items.length;s.items.length=0;watches.splice(watches.indexOf(s),1);"
    " if(!watchCount)dom('watch',0,0)}};"
    "function sizes(r){return [{inlineSize:r.width,blockSize:r.height}]}"
    "function deliver(){watches.slice().forEach(function(s){var entries=[];"
    " s.items.forEach(function(m){var a=dimensions(ids.get(m.target)),q=m.box==='border-box'?a.box:a.content;"
    "  if(q.width===m.w&&q.height===m.h)return;m.w=q.width;m.h=q.height;"
    "  entries.push({target:m.target,contentRect:a.content,contentBoxSize:sizes(a.content),"
    "    borderBoxSize:sizes(a.box),devicePixelContentBoxSize:sizes(a.content)})});"
    " if(entries.length)try{s.cb.call(s.observer,entries,s.observer)}catch(err){}})}"
    "g.ResizeObserver=ResizeObserver;"
    "Object.defineProperty(g,'innerWidth',{get:function(){return dom('vw',0)}});"
    "Object.defineProperty(g,'innerHeight',{get:function(){return dom('vh',0)}});"
    "function topY(){return dom('scrollY',0)}"
    "function setY(y){dom('scroll',0,Number(y))}"
    "Object.defineProperty(g,'scrollY',{get:topY});Object.defineProperty(g,'pageYOffset',{get:topY});"
    "Object.defineProperty(g,'scrollX',{get:function(){return 0}});"
    "Object.defineProperty(g,'pageXOffset',{get:function(){return 0}});"
    "function position(arg,y){return arg&&typeof arg==='object'?arg.top:y}"
    "g.scroll=g.scrollTo=function(x,y){var v=position(x,y);if(v!==undefined)setY(v)};"
    "g.scrollBy=function(x,y){var v=position(x,y);if(v!==undefined)setY(topY()+Number(v))};"
    "function classTokens(i,e){"
    " function read(){return dom('classes',i)}"
    " function token(t){t=String(t);if(!t||/[\\t\\n\\f\\r ]/.test(t)){"
    "   var err=new Error('Invalid class token');err.name=t?'InvalidCharacterError':'SyntaxError';throw err}return t}"
    " function edit(args,add){var keys=Array.prototype.map.call(args,token),a=read();"
    "   keys.forEach(function(k){var n=a.indexOf(k);if(add&&n<0)a.push(k);if(!add&&n>=0)a.splice(n,1)});"
    "   if(a.length||e.hasAttribute('class'))e.className=a.join(' ')}"
    " var list={item:function(k){return read()[k>>>0]||null},contains:function(k){return read().indexOf(String(k))>=0},"
    "   add:function(){edit(arguments,true)},remove:function(){edit(arguments,false)},"
    "   toggle:function(t,force){t=token(t);var has=list.contains(t),on=arguments.length>1?!!force:!has;"
    "     if(on!==has)edit([t],on);return on},"
    "   replace:function(t,u){t=token(t);u=token(u);var a=read(),n=a.indexOf(t),m=a.indexOf(u);"
    "     if(n<0)return false;if(m<0)a[n]=u;else if(m!==n){a[Math.min(n,m)]=u;a.splice(Math.max(n,m),1)}"
    "     e.className=a.join(' ');return true},"
    "   toString:function(){return e.className},values:function(){return read().values()},"
    "   forEach:function(fn,that){var self=this;read().forEach(function(t,k){fn.call(that,t,k,self)})}};"
    " list[Symbol.iterator]=list.values;"
    " Object.defineProperty(list,'length',{get:function(){return read().length}});"
    " Object.defineProperty(list,'value',{get:function(){return e.className},set:function(v){e.className=v}});"
    " return new Proxy(list,{get:function(t,k){return typeof k==='string'&&String(k>>>0)===k?read()[k]:t[k]}})}"
    /* Keep only child node numbers between reads. A mutation invalidates
       the list on the next access, including during iteration. */
    "function liveList(i,op,filter,doc){"
    " var group=filter!==undefined,rev,items;"
    " function current(){var r=dom('revision',i);if(r!==rev){items=dom('group',i,op,filter,!!doc);rev=r}return items}"
    " function item(n){n=n>>>0;if(n>8192)return null;return wrap(group?current()[n]:dom(op,i,n))}"
    " var list={item:item};Object.defineProperty(list,'length',{get:function(){return group?current().length:dom(op,i)}});"
    " list[Symbol.iterator]=function(){return Array.prototype.values.call(this)};"
    " if(op==='childNodes'||op==='names')list.forEach=function(fn,that){for(var k=0;k<this.length;k++)fn.call(that,item(k),k,this)};"
    " else list.namedItem=function(name){name=String(name);if(!name)return null;"
    "  if(group||op==='options'||op==='selectedOptions'){for(var k=0,n=list.length;k<n;k++){var el=item(k);"
    "   if(el&&(el.id===name||el.getAttribute('name')===name))return el}return null}"
    "  for(var x=wrap(dom('edge',i,'first',1));x;x=x.nextElementSibling)"
    "   if(x.id===name||x.getAttribute('name')===name)return x;return null};"
    " return new Proxy(list,{get:function(t,k){if(typeof k!=='string')return t[k];"
    "  if(String(k>>>0)===k)return item(k)||undefined;"
    "  if(group&&list.namedItem&&!(k in t))return list.namedItem(k)||undefined;return t[k]},"
    "  has:function(t,k){if(k in t)return true;if(typeof k!=='string')return false;"
    "   if(String(k>>>0)===k)return +k<t.length;return !!(group&&list.namedItem&&list.namedItem(k))}})}"
    "function lookup(obj,i,doc){"
    " obj.getElementsByTagName=function(k){return liveList(i,'tags',String(k),doc)};"
    " obj.getElementsByClassName=function(k){return liveList(i,'classes',String(k),doc)}}"
    "function snapshot(a){var l=a.map(wrap);Object.defineProperty(l,'item',{value:function(k){return l[k>>>0]||null}});return l}"
    "function problem(name){var err=new Error(name);err.name=name;throw err}"
    /* Read the current attributes even through a dataset saved before a
       script added, changed or removed a data-* attribute. The proxy never
       writes keys like __proto__ onto the JavaScript object itself. */
    "function dataMap(e){"
    " function attr(k){return 'data-'+k.replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase()})}"
    " function read(k){if(typeof k!=='string'||/-[a-z]/.test(k))return;"
    "  var v=e.getAttribute(attr(k));if(v!==null)return v}"
    " return new Proxy(Object.create(null),{"
    "  get:function(t,k){return read(k)},has:function(t,k){return read(k)!==undefined},"
    "  set:function(t,k,v){if(typeof k!=='string')return false;"
    "   if(/-[a-z]/.test(k))problem('SyntaxError');"
    "   if(/[\\s\\x00\\x22'\\x2f<>=]/.test(k))problem('InvalidCharacterError');"
    "   e.setAttribute(attr(k),String(v));return true},"
    "  deleteProperty:function(t,k){if(read(k)!==undefined)e.removeAttribute(attr(k));return true},"
    "  ownKeys:function(){return e.getAttributeNames().filter(function(k){return k.slice(0,5)==='data-'})"
    "   .map(function(k){return k.slice(5).replace(/-[a-z]/g,function(c){return c[1].toUpperCase()})})},"
    "  getOwnPropertyDescriptor:function(t,k){var v=read(k);if(v!==undefined)"
    "   return {value:v,enumerable:true,configurable:true,writable:true}}"
    " })}"
    "function wrap(i){if(i==null)return null;if(cache[i])return cache[i];"
    " var e=new EventTarget();cache[i]=e;ids.set(e,i);e.nodeType=dom('kind',i);e.ownerDocument=d;"
    " function getter(k,fn){Object.defineProperty(e,k,{get:fn})}"
    " function edge(k,dir,kind){getter(k,function(){return wrap(dom('edge',i,dir,kind))})}"
    " getter('parentElement',function(){return wrap(dom('parent',i))});"
    " getter('parentNode',function(){return e===d.documentElement?d:e.parentElement});"
    " getter('isConnected',function(){return dom('contains',0,i)});"
    " e.contains=function(x){return dom('contains',i,ids.get(x))};"
    " edge('nextSibling','next',0);edge('previousSibling','prev',0);"
    " edge('nextElementSibling','next',1);edge('previousElementSibling','prev',1);"
    " var txt={get:function(){return dom('read',i)},set:function(v){dom('write',i,v==null?'':String(v))}};"
    " Object.defineProperty(e,'textContent',txt);e.remove=function(){dom('detach',i)};"
    " if(e.nodeType!==1){e.nodeName=e.nodeType===3?'#text':'#comment';"
    "  Object.defineProperty(e,'data',txt);Object.defineProperty(e,'nodeValue',txt);return e}"
    " edge('firstChild','first',0);edge('lastChild','last',0);"
    " edge('firstElementChild','first',1);edge('lastElementChild','last',1);"
    " var children,nodes;getter('children',function(){return children||(children=liveList(i,'children'))});"
    " getter('childNodes',function(){return nodes||(nodes=liveList(i,'childNodes'))});"
    " getter('childElementCount',function(){return dom('children',i)});"
    " e.hasChildNodes=function(){return e.firstChild!==null};"
    " e.tagName=dom('tag',i).toUpperCase();e.nodeName=e.tagName;"
    " e.getBoundingClientRect=function(){return dimensions(i).box};"
    " e.getClientRects=function(){var b=dimensions(i).box;return b.width||b.height?[b]:[]};"
    " getter('clientWidth',function(){return e===d.documentElement?g.innerWidth:dimensions(i).cw});"
    " getter('clientHeight',function(){return e===d.documentElement?g.innerHeight:dimensions(i).ch});"
    " getter('scrollHeight',function(){return e===d.documentElement?Math.max(g.innerHeight,dom('extent',0)):dimensions(i).ch});"
    " getter('scrollWidth',function(){return e.clientWidth});"
    " Object.defineProperty(e,'scrollTop',{get:function(){return e===d.documentElement?topY():0},set:function(v){if(e===d.documentElement)setY(v)}});"
    " e.scrollIntoView=function(opts){var b=opts&&opts.block;"
    "  dom('reveal',i,opts===false||b==='end'?1:b==='center'?2:b==='nearest'?3:0)};"
    " getter('offsetWidth',function(){return dimensions(i).box.width});"
    " getter('offsetHeight',function(){return dimensions(i).box.height});"
    " e.getAttributeNames=function(){return dom('names',i)};"
    " var data;getter('dataset',function(){return data||(data=dataMap(e))});"
    " e.getAttribute=function(k){return dom('get',i,String(k).toLowerCase())};"
    " e.setAttribute=function(k,v){k=String(k).toLowerCase();dom('set',i,k,String(v));if(k==='onclick')raw=undefined};"
    " e.removeAttribute=function(k){k=String(k).toLowerCase();dom('unset',i,k);if(k==='onclick')raw=undefined};"
    " e.toggleAttribute=function(k,force){var has=e.hasAttribute(k),on=arguments.length>1?!!force:!has;"
    "  if(on&&!has)e.setAttribute(k,'');else if(!on&&has)e.removeAttribute(k);return on};"
    " Object.defineProperty(e,'hidden',{get:function(){return e.hasAttribute('hidden')},"
    "  set:function(v){e.toggleAttribute('hidden',!!v)}});"
    /* A property assignment takes precedence until the attribute changes.
       Cache failed parses too, and cap re-compilations across the realm. */
    " if(handlers){var raw,callback=null;"
    " Object.defineProperty(e,'onclick',{configurable:true,get:function(){"
    " var v=dom('get',i,'onclick');"
    " if(v!==raw){raw=v;callback=null;"
    " if(v&&v.length<=4096&&attempts<64){attempts++;"
    " try{callback=makeHandler('event',v)}catch(err){}}}return callback},"
    " set:function(v){raw=dom('get',i,'onclick');callback=typeof v==='function'?v:null}})}"
    " e.click=function(){click(i,0,0,false)};"
    " if(e.tagName==='LABEL'){Object.defineProperty(e,'htmlFor',attr('for'));"
    "  getter('control',function(){return wrap(dom('for',i))})}"
    " function boolAttr(k){return {get:function(){return e.hasAttribute(k)},"
    "  set:function(v){e.toggleAttribute(k,!!v)}}}"
    " if(e.tagName==='SELECT'||e.tagName==='OPTION'||e.tagName==='OPTGROUP')"
    "  Object.defineProperty(e,'disabled',boolAttr('disabled'));"
    " if(e.tagName==='OPTION'){"
    "  Object.defineProperty(e,'selected',{get:function(){return dom('selected',i)},"
    "   set:function(v){dom('selected',i,!!v)}});"
    "  Object.defineProperty(e,'defaultSelected',boolAttr('selected'));"
    "  Object.defineProperty(e,'value',{get:function(){var v=e.getAttribute('value');"
    "   return v===null?e.text:v},set:attr('value').set});"
    "  Object.defineProperty(e,'label',{get:function(){return e.getAttribute('label')||e.text},"
    "   set:attr('label').set});"
    "  Object.defineProperty(e,'text',{get:function(){return dom('optionText',i)},set:txt.set});getter('index',function(){return dom('index',i)})}"
    " if(e.tagName==='SELECT'){"
    "  var options=liveList(i,'options'),selected=liveList(i,'selectedOptions');"
    "  getter('options',function(){return options});getter('selectedOptions',function(){return selected});"
    "  getter('length',function(){return options.length});getter('type',function(){return e.multiple?'select-multiple':'select-one'});"
    "  Object.defineProperty(e,'name',attr('name'));Object.defineProperty(e,'multiple',boolAttr('multiple'));"
    "  Object.defineProperty(e,'required',boolAttr('required'));"
    "  Object.defineProperty(e,'selectedIndex',{get:function(){return dom('index',i)},"
    "   set:function(v){dom('index',i,Number(v))}});"
    "  Object.defineProperty(e,'value',{get:function(){var x=selected.item(0);return x?x.value:''},"
    "   set:function(v){dom('choose',i,String(v))}});"
    "  e.item=options.item;e.namedItem=options.namedItem;"
    "  e.add=function(el,before){if(typeof before==='number')before=options.item(before);"
    "   if(before)before.parentNode.insertBefore(el,before);else e.appendChild(el)};"
    "  e.remove=function(n){if(!arguments.length)dom('detach',i);else{var o=options.item(n);if(o)o.remove()}};"
    "  e.focus=function(){focus(i)};e.blur=function(){if(dom('active',0)===i)focus(0)}}"
    " if(e.tagName==='INPUT'||e.tagName==='BUTTON'||e.tagName==='TEXTAREA'){"
    "  Object.defineProperty(e,'disabled',{get:function(){return e.hasAttribute('disabled')},"
    "   set:function(v){e.toggleAttribute('disabled',!!v)}});"
    "  Object.defineProperty(e,'name',attr('name'));"
    "  if(e.tagName==='TEXTAREA')Object.defineProperty(e,'type',{value:'textarea'});"
    "  else Object.defineProperty(e,'type',{get:function(){return (e.getAttribute('type')||"
    "    (e.tagName==='BUTTON'?'submit':'text')).toLowerCase()},set:attr('type').set});"
    "  Object.defineProperty(e,'value',{get:function(){if(dom('editing',i))return dom('value',i);"
    "   var v=e.getAttribute('value');return v===null?(e.type==='checkbox'||e.type==='radio'?'on':''):v},"
    "   set:function(v){if(dom('editing',i))dom('value',i,v==null?'':String(v));else e.setAttribute('value',v)}});"
    "  if(e.tagName!=='BUTTON'){Object.defineProperty(e,'defaultValue',e.tagName==='TEXTAREA'?txt:attr('value'));"
    "   Object.defineProperty(e,'textLength',{get:function(){return e.value.length}});"
    "   Object.defineProperty(e,'readOnly',{get:function(){return e.hasAttribute('readonly')},"
    "     set:function(v){e.toggleAttribute('readonly',!!v)}});"
    "   e.setSelectionRange=function(a,b){dom('selection',i,Number(a),Number(b))};"
    "   e.select=function(){e.setSelectionRange(0,e.value.length)};"
    "   Object.defineProperty(e,'selectionStart',{get:function(){return dom('selection',i,'start')},"
    "     set:function(v){e.setSelectionRange(v,Math.max(v,e.selectionEnd))}});"
    "   Object.defineProperty(e,'selectionEnd',{get:function(){return dom('selection',i,'end')},"
    "     set:function(v){e.setSelectionRange(e.selectionStart,v)}})}"
    "  e.focus=function(){focus(i)};e.blur=function(){if(dom('active',0)===i)focus(0)};"
    "  if(e.tagName==='INPUT'){Object.defineProperty(e,'checked',{get:function(){return dom('checked',i)},"
    "   set:function(v){dom('checked',i,!!v)}});"
    "   Object.defineProperty(e,'defaultChecked',{get:function(){return e.hasAttribute('checked')},"
    "    set:function(v){e.toggleAttribute('checked',!!v)}})}}"
    " var tokens;Object.defineProperty(e,'classList',{get:function(){return tokens||(tokens=classTokens(i,e))},"
    "  set:function(v){e.className=v}});"
    " e.querySelector=function(k){return wrap(dom('find',i,String(k)))};"
    " lookup(e,i,false);e.querySelectorAll=function(k){return snapshot(dom('all',i,String(k)))};"
    " e.matches=function(k){return dom('matches',i,String(k))};"
    " e.closest=function(k){return wrap(dom('closest',i,String(k)))};"
    " e.insertBefore=function(x,ref){if(!ids.has(x))throw new TypeError('Expected a node');"
    "  if(ref!=null&&(!ids.has(ref)||dom('parent',ids.get(ref))!==i))problem('NotFoundError');"
    "  if(!dom('append',i,ids.get(x),ref==null?null:ids.get(ref)))problem('HierarchyRequestError');return x};"
    " e.appendChild=function(x){return e.insertBefore(x,null)};"
    " e.removeChild=function(x){if(!ids.has(x)||dom('parent',ids.get(x))!==i)problem('NotFoundError');"
    "  dom('detach',ids.get(x));return x};"
    " e.append=function(){for(var j=0;j<arguments.length;j++){var x=arguments[j];"
    "  e.appendChild(ids.has(x)?x:d.createTextNode(x))}};"
    " Object.defineProperty(e,'innerText',txt);"
    " function html(k){return {get:function(){return dom('html',i,k)},"
    "  set:function(v){dom('markup',i,k,v==null?'':String(v))}}}"
    " Object.defineProperty(e,'innerHTML',html('inner'));Object.defineProperty(e,'outerHTML',html('outer'));"
    " e.insertAdjacentHTML=function(pos,value){var p=String(pos).toLowerCase();"
    "  if(['beforebegin','afterbegin','beforeend','afterend'].indexOf(p)<0)problem('SyntaxError');"
    "  dom('markup',i,p,String(value))};"
    " function attr(k){return {get:function(){return e.getAttribute(k)||''},set:function(v){e.setAttribute(k,v)}}}"
    " Object.defineProperty(e,'id',attr('id'));Object.defineProperty(e,'className',attr('class'));"
    " if(e.tagName==='IFRAME')Object.defineProperty(e,'srcdoc',attr('srcdoc'));"
    " function address(k){Object.defineProperty(e,k,{get:function(){var v=e.getAttribute(k);if(v===null)return '';"
    "  try{return new URL(v,d.URL).href}catch(x){return v}},set:attr(k).set})}"
    " if(e.tagName==='A'||e.tagName==='AREA'){address('href');Object.defineProperty(e,'target',attr('target'))}"
    " if(e.tagName==='SCRIPT'||e.tagName==='IMG'||e.tagName==='IFRAME'){address('src');"
    "  if(e.tagName==='IMG'){Object.defineProperty(e,'alt',attr('alt'));"
    "   getter('naturalWidth',function(){return dom('image',i,'width')});"
    "   getter('naturalHeight',function(){return dom('image',i,'height')});"
    "   getter('complete',function(){return dom('image',i,'complete')})}}"
    " if(e.tagName==='SCRIPT'){"
    "  function flag(k){Object.defineProperty(e,k,{get:function(){return e.hasAttribute(k)},"
    "   set:function(v){e.toggleAttribute(k,!!v)}})}flag('async');flag('defer')}"
    " e.hasAttribute=function(k){return e.getAttribute(k)!==null};"
    " var style;Object.defineProperty(e,'style',{get:function(){"
    "  if(style)return style; style={};Object.defineProperty(style,'cssText',attr('style'));"
    "  style.getPropertyValue=function(p){return dom('style',i,String(p))};"
    "  style.setProperty=function(p,v,t){dom('style',i,String(p),v==null?'':String(v),t)};"
    "  style.removeProperty=function(p){var v=style.getPropertyValue(p);style.setProperty(p,'');return v};"
    "  'color background backgroundColor display visibility width height fontSize fontWeight opacity margin padding textAlign'.split(' ').forEach(function(k){"
    "   var p=k.replace(/[A-Z]/g,function(c){return '-'+c.toLowerCase()});"
    "   Object.defineProperty(style,k,{get:function(){return style.getPropertyValue(p)},set:function(v){style.setProperty(p,v)}})});"
    "  return style}});"
    " return e}"
    "var d=g.document=new EventTarget();d.nodeType=9;d.defaultView=g;d.location=g.location;"
    "d.URL=g.location.href;lookup(d,0,true);"
    "var rootRev,rootNode;function rootElement(){var r=dom('revision',0);"
    " if(r!==rootRev){rootNode=wrap(dom('top',0));rootRev=r}return rootNode}"
    "Object.defineProperty(d,'documentElement',{get:rootElement});Object.defineProperty(d,'scrollingElement',{get:rootElement});"
    "d.getElementsByName=function(k){return liveList(0,'names',String(k),true)};"
    "['images','links','forms','scripts'].forEach(function(k){var list;Object.defineProperty(d,k,{get:function(){"
    " return list||(list=liveList(0,k,'',true))}})});"
    "Object.defineProperty(d,'currentScript',{get:function(){return wrap(dom('script',0))}});"
    "Object.defineProperty(d,'readyState',{get:function(){return ['loading','interactive','complete'][dom('phase',0)]}});"
    "d.querySelector=function(k){return wrap(dom('find',0,String(k),1))};"
    "d.querySelectorAll=function(k){return snapshot(dom('all',0,String(k),1))};"
    "d.contains=function(x){return x===d||dom('contains',0,ids.get(x))};"
    "d.createTextNode=function(v){return wrap(dom('text',0,String(v)))};"
    "d.getElementById=function(k){return wrap(dom('byId',0,String(k)))};"
    "d.createElement=function(k){return wrap(dom('new',0,String(k).toLowerCase()))};"
    "g.Option=function Option(text,value,def,on){var o=d.createElement('option');"
    " if(text!==undefined)o.text=String(text);if(value!==undefined)o.value=String(value);"
    " o.defaultSelected=!!def;o.selected=!!on;return o};"
    "d.body=d.querySelector('body')||d.documentElement;d.head=d.querySelector('head');"
    "Object.defineProperty(d,'title',{get:function(){var e=d.querySelector('title');return e?e.textContent:''},"
    " set:function(v){var e=d.querySelector('title')||(d.head||d.documentElement).appendChild(d.createElement('title'));e.textContent=v}});"
    "Object.defineProperty(d,'activeElement',{get:function(){var i=dom('active',0);return i?wrap(i):d.body}});"
    "function focus(i){var old=dom('active',0);if(old===i)return;"
    " if(i&&(!dom('control',i)||wrap(i).disabled))return;"
    " if(old&&dom('finish',old))bubble(old,new Event('change',{bubbles:true}));"
    " if(old!==dom('active',0))return;"
    " var next=dom('focus',i);if(old===next)return;"
    " if(old)wrap(old).dispatchEvent(new Event('blur'));"
    " if(next&&dom('active',0)===next)wrap(next).dispatchEvent(new Event('focus'))}"
    "function bubble(i,e){var path=[];"
    " while(i!=null){path.push(wrap(i));i=dom('parent',i)}path.push(d,g);"
    " Object.defineProperty(e,'target',{get:function(){return path[0]},set:function(){}});"
    " for(var k=0;k<path.length&&!e.stopped;k++)path[k].dispatchEvent(e);"
    " return !e.defaultPrevented}"
    "var clicking=Object.create(null);"
    "function click(i,x,y,user){if(clicking[i])return;"
    " var ctl=dom('control',i);if(ctl&&wrap(ctl).disabled)return;"
    " clicking[i]=true;try{"
    "  if(user)focus(ctl);"
    "  var e=new Event('click',{bubbles:true,cancelable:true});"
    "  e.clientX=e.pageX=x;e.clientY=y;e.pageY=y+topY();e.button=0;e.buttons=0;"
    "  var toggled=ctl&&dom('toggle',ctl),ok=false,change=false;"
    "  try{ok=bubble(i,e)}finally{if(toggled)change=dom('commit',ctl,ok)}"
    "  if(change){bubble(ctl,new Event('input',{bubbles:true}));bubble(ctl,new Event('change',{bubbles:true}))}"
    "  if(ok&&!ctl){var hash=dom('fragment',i);if(hash!==null){"
    "    var old=d.URL,next=old.split('#')[0]+hash;"
    "    if(old!==next){d.URL=g.location.href=next;g.location.hash=hash==='#'?'':hash;"
    "      g.setTimeout(function(){var ev=new Event('hashchange');ev.oldURL=old;ev.newURL=next;"
    "        g.dispatchEvent(ev)},0)}"
    "    return 0}"
    "   var target=dom('label',i);if(target!==null)return click(target,x,y,user)}"
    "  return ok?ctl:0"
    " }finally{delete clicking[i]}}"
    "function notify(type,index,key,code,kc,shift,ctrl,kind){"
    " if(type==='keydown'||type==='keyup'||type==='beforeinput'||type==='input'||type==='change'){"
    "  var ev=new Event(type,{bubbles:true,cancelable:type==='keydown'||type==='beforeinput'});"
    "  if(type==='keydown'||type==='keyup'){ev.key=key;ev.code=code;ev.keyCode=ev.which=kc;"
    "   ev.ctrlKey=ctrl;ev.shiftKey=shift;ev.altKey=ev.metaKey=false;ev.repeat=false}"
    "  else if(kind){ev.inputType=kind;ev.data=kind==='insertText'?key:null;ev.isComposing=false}"
    "  return !bubble(index,ev)}"
    " if(type==='scroll'){d.dispatchEvent(new Event(type));g.dispatchEvent(new Event(type));return}"
    " if(type==='geometry'){if(index)g.dispatchEvent(new Event('resize'));deliver();return}"
    " var ready=type==='DOMContentLoaded',e=new Event(type,{bubbles:ready});"
    " if(index>=0){wrap(index).dispatchEvent(e);return}"
    " if(ready)Object.defineProperty(e,'target',{get:function(){return d},set:function(){}});"
    " if(type!=='load')d.dispatchEvent(e);"
    " if(type==='load'||(ready&&!e.stopped))g.dispatchEvent(e)}"
    "return {parent:parent,click:click,notify:notify};})";

static void jf_poll(jval arg);

/* Child resources stay on the containing document's HTTP(S) origin.
   Check the final URL too, since an initial URL may redirect. */
static int jf_resource_origin(jframe *f,const char *url) {
    if (!jf_network_ok(url) || f->opaque) return 0;
    jurl *u=(jurl *)malloc(sizeof(jurl));
    int ok=u && ju_parse(url,0,u) && js_str_is(ju_origin(&jd_J,u),f->origin);
    free(u);
    return ok;
}
enum { JF_SCRIPT=1, JF_STYLE=2, JF_IMAGE=3, JF_NESTED=4 };
static int jf_resource_begin(jframe *f,const char *src,int kind,int node) {
    if (f->inline_only || (kind==JF_SCRIPT && f->files>=6) || (kind==JF_STYLE && f->nsheets>=4) ||
        f->bytes>=JF_BYTES || !jd_ask_start || !jd_ask_poll || !jd_ask_end) return 0;
    jurl *base_url=(jurl *)malloc(sizeof(jurl)), *url=(jurl *)malloc(sizeof(jurl));
    const char *base=kind==JF_NESTED ? jf_nested_base(f) :
                     jf_network_ok(f->url) ? f->url : jd_base();
    jstr *full=base_url && url && base && ju_parse(base,0,base_url) && ju_parse(src,base_url,url) ?
               ju_href(&jd_J,url) : 0;
    free(base_url);
    free(url);
    if (!full || full->len>=URL_TEXT || !jf_resource_origin(f,full->s)) return 0;
    int limit=JF_BYTES-f->bytes;
    if (kind==JF_NESTED && limit>JF_NESTED_BYTES) limit=JF_NESTED_BYTES;
    int id=jf_fetch_start ? jf_fetch_start(f,full->s,kind,node,limit) :
        jd_ask_start("GET",full->s,0,0,0,"",limit);
    if (id<0) return 0;
    if (!jd_later_native(jf_poll,js_num(f->serial),1)) {jd_ask_end(id);return 0;}
    if (kind==JF_SCRIPT) {
        f->files++;
        f->requested_script=node;
    } else if (kind==JF_STYLE) f->sheet_at[f->nsheets++]=node;
    f->request=id+1;
    f->external=kind;
    return 1;
}
static void jf_execute(jframe *f,int node,const char *code,int len) {
    int started=ticks();
    if (f->slot<0) {
        f->slot=jw_new(f->url,jd_attr(f->el,"name"),1);
        if (f->slot<0) return;
        /* An external script can start after the first raster was cached. */
        if (f->paint) { f->revision++; jd_dirty=1; }
        jworker *w=&jw[f->slot];
        jctx *W=w->J;
        W->time_cap=40;
        jval init=js_eval_source(W,js_str(W,JF_PRELUDE),W->global,W->global_lex,js_undef());
        jval args[]={js_from_obj(W->global_obj),js_from_obj(js_native(W,"dom",jf_dom)),
                     js_from_obj(js_native(W,"postMessage",jf_to_parent)),js_from_str(js_str(W,f->origin)),
                     js_bool(f->scriptable && !f->inline_only)};
        if (!js_callable(init) || W->sig!=JS_OK) return;
        jval api=js_call(W,init,js_undef(),args,5);
        if (!js_is_obj(api) || W->sig!=JS_OK) return;
        w->parent=js_get(W,api,js_str(W,"parent"));
        f->click=js_get(W,api,js_str(W,"click"));
        f->notify=js_get(W,api,js_str(W,"notify"));
        w->parent_origin=js_from_str(js_str(W,f->parent));
        if (!js_is_obj(w->parent) || W->sig!=JS_OK) return;
    }

    jctx *W=jw[f->slot].J;
    f->active_script=node+1;
    js_run(W,code,len);
    f->active_script=0;
    jw_after(f->slot);
    f->cpu+=ticks()-started;
}
static int jf_click(jframe *f,int node,int x,int y) {
    if (!f->tree || node<0 || node>=f->tree->count) return 0;
    /* A document with only a click handler needs a child realm on
       activation. Never evaluate an attribute in the containing page. */
    if (f->slot<0 && f->scriptable && !f->inline_only &&
        f->cpu<50 && f->scripts<JF_SCRIPTS && f->phase==2) {
        int steps=0;
        for (int p=node;p>0 && steps++<128;p=f->tree->nodes[p].parent) {
            if (f->tree->nodes[p].kind!=DN_ELEMENT) continue;
            const char *action=dom_attr(f->tree,p,"onclick");
            if (action && *action && w_len(action)<=4096) {
                f->scripts++;
                jf_execute(f,-1,"",0);
                break;
            }
        }
    }
    if (f->slot<0 || !js_callable(f->click)) {
        int el=jf_control(f->tree,node);
        if (!el && jf_fragment(f,node)) { jf_focus(f,0); return 0; }
        if (!el) {
            int label=dom_label_target(f->tree,node);
            if (label>0) el=jf_control(f->tree,label);
        }
        jf_focus(f,el);
        if (el>0) jf_toggle(f,el,0);
        return el;
    }
    jctx *W=jw[f->slot].J;
    if (!W || W->ran_out) return 0;
    W->steps=0;
    W->sig=JS_OK;
    jval args[]={js_num(node),js_num(x),js_num(y),js_bool(1)};
    jval result=js_call(W,f->click,js_undef(),args,4);
    int chosen=W->sig==JS_OK && result.t==JS_NUM ? js_d_to_i32(result.num) : 0;
    /* A script deadline can interrupt a nested activation. */
    while (f->nchoices) {
        dom_cancel_choice(f->tree,f->choices[--f->nchoices]);
        jf_change(f);
    }
    jw_after(f->slot);
    return chosen>0 && chosen==jf_focused(f) ? chosen : 0;
}

/* Do not evaluate event dispatch as page source. The script can declare
   its own document or window binding, and pending promise jobs must not
   observe the previous currentScript. */
static void jf_notify(jframe *f,const char *name,int node) {
    if (f->slot<0 || !js_callable(f->notify) || f->cpu>=50) return;
    jctx *W=jw[f->slot].J;
    if (!W || W->ran_out) return;
    int start=ticks();
    W->steps=0;
    W->sig=JS_OK;
    jval args[]={js_from_str(js_str(W,name)),js_num(node)};
    js_call(W,f->notify,js_undef(),args,2);
    jw_after(f->slot);
    f->cpu+=ticks()-start;
}

/* Each key stays inside the clicked frame. Keep the worker's per-call
   budget, but do not spend the initial resource-loading allowance on
   typing. No clipboard bytes are passed to event handlers. */
static inline int jf_key_event(jframe *f,int node,const char *name,const jd_keyinfo *ki,const char *kind) {
    if (f->slot<0 || !js_callable(f->notify)) return 0;
    jctx *W=jw[f->slot].J;
    if (!W || W->ran_out || f->stale) return 1;
    W->steps=0;
    W->sig=JS_OK;
    jval args[]={js_from_str(js_str(W,name)),js_num(node),
                 ki ? js_from_str(js_str(W,ki->key)) : js_undef(),
                 ki ? js_from_str(js_str(W,ki->code)) : js_undef(),
                 js_num(ki ? ki->keycode : 0),js_bool(ki && ki->shift),js_bool(ki && ki->ctrl),
                 kind ? js_from_str(js_str(W,kind)) : js_undef()};
    jval result=js_call(W,f->notify,js_undef(),args,8);
    int cancel=W->sig!=JS_OK || js_to_bool(result);
    jw_after(f->slot);
    return cancel;
}

static inline void jf_leave(jframe *f,int next) {
    int active=jf_focused(f);
    if (active==next) return;
    if (jf_commit_edit(f,active)) jf_key_event(f,active,"change",0,0);
    if (active!=jf_focused(f)) return;
    jf_focus(f,next);
    if (active) jf_key_event(f,active,"blur",0,0);
    if (next && next==jf_focused(f)) jf_key_event(f,next,"focus",0,0);
}

static void jd_frame_blur(int node) {
    jframe *f=jf_get(node);
    if (f && f->tree && f->interacting) {
        f->interacting=0;
        jf_leave(f,0);
    }
}

/* A navigation or a removed shadow host invalidates a queued delivery.
   A later document in the same slot has a different serial number. */
static void jf_size_due(jval arg) {
    for (int i=0;i<JF_MAX;i++) {
        jframe *f=jf_list+i;
        if (!f->serial || f->serial!=(unsigned)arg.num) continue;
        f->size_due=0;
        if (f->stale || !jd_connected_deep(f->el)) return;
        int resize=f->resized, scroll=f->scroll_event;
        f->resized=f->scroll_event=0;
        if (f->watching || resize) jf_notify(f,"geometry",resize);
        if (scroll && !f->stale) jf_notify(f,"scroll",-1);
        return;
    }
}

static int jf_inert(ddoc *d,int node) {
    for (int k=d->nodes[node].parent;k>=0;k=d->nodes[k].parent)
        if (w_same_fold(dom_tag_name(d,k),"template") || d->nodes[k].tag==T_IFRAME) return 1;
    return !dom_contains(d,d->root,node);
}

static void jf_picture_finish(jframe *f,jf_picture *pic,int loaded) {
    pic->complete=1;
    if (!jf_picture_current(f,pic)) return;
    if (jf_inert(f->tree,pic->node)) { jf_picture_forget(f,pic->node);return; }
    if (loaded) {
        f->revision++;
        jd_dirty=1;
    }
    jf_notify(f,loaded ? "load" : "error",pic->node);
}

/* Images should not block parser scripts or DOMContentLoaded. Serialize
   them before window load, sharing the frame byte and connection limits.
   Do not grant a network origin to opaque sandboxed documents. */
static int jf_pictures(jframe *f) {
    ddoc *d=f->tree;
    if (!jf_picture_take || f->inline_only) return 0;
    while (f->image_cursor<d->count && f->nimages<JF_PICTURES) {
        int i=f->image_cursor++;
        if (d->nodes[i].tag!=T_IMG || jf_picture_of(f,i) || jf_inert(d,i)) continue;
        const char *src=dom_attr(d,i,"src");
        if (!src || !*src) continue;
        jf_picture *pic=&f->images[f->nimages++];
        pic->node=i;
        pic->source=src-d->arena;
        int ok=0;
        if (!dom_attr(d,i,"integrity") && f->bytes<JF_BYTES) {
            if (w_starts_fold(src,"data:image/")) ok=jf_picture_take(f,pic,0,0);
            else if (!f->opaque && !dom_attr(d,i,"crossorigin") &&
                     jf_resource_begin(f,src,JF_IMAGE,i)) return 1;
        }
        jf_picture_finish(f,pic,ok);
    }
    return 0;
}

/* Only one passive level under a same-origin document. Check both
   ends of the fetch and decline ambiguous bases or embedding policies. */
static int jf_nested_parent(jframe *f) {
    if (!f->tree || f->el<0 || f->opaque || f->inline_only || !jf_creator_allows_inline() ||
        !jf_nested_base(f) || !w_same(f->origin,f->parent) || w_same(f->origin,"null") ||
        jd_attr(f->el,"sandbox") || jd_attr(f->el,"credentialless") || jd_attr(f->el,"csp")) return 0;
    if (!jf_network_ok(f->url) && jf_meta_policy(jd_doc)) return 0;
    ddoc *d=f->tree;
    for (int i=0;i<d->count;i++) {
        if (d->nodes[i].kind!=DN_ELEMENT) continue;
        if (d->nodes[i].tag==T_META && dom_attr(d,i,"http-equiv")) return 0;
        if (w_same_fold(dom_tag_name(d,i),"base")) return 0;
    }
    return 1;
}

static const char *jf_nested_src(jframe *f,int node) {
    ddoc *d=f->tree;
    if (node<=0 || node>=d->count || d->nodes[node].tag!=T_IFRAME || jf_inert(d,node) ||
        dom_attr(d,node,"srcdoc") || dom_attr(d,node,"sandbox") || dom_attr(d,node,"csp") ||
        dom_attr(d,node,"credentialless") || dom_attr(d,node,"integrity")) return 0;
    const char *src=dom_attr(d,node,"src");
    return src && *src && *src!='#' ? src : 0;
}

static int jf_nested_index(const jframe *f,int node) {
    for (int k=0;k<f->nnested;k++) if (f->nested[k].node==node) return k;
    return -1;
}

static const char *jf_nested_text(jframe *f,int node) {
    int k=jf_nested_index(f,node);
    return k>=0 && f->nested[k].html && jf_nested_src(f,node) && jf_nested_parent(f) ?
           f->nested[k].html : 0;
}

static int jf_nested_begin(jframe *f) {
    ddoc *d=f->tree;
    if (f->nnested>=JF_NESTED_LOADS || f->nested_cursor>=d->count) return 0;
    int checked=0;
    while (f->nested_cursor<d->count && f->nnested<JF_NESTED_LOADS) {
        int i=f->nested_cursor++;
        if (d->nodes[i].tag!=T_IFRAME || jf_nested_index(f,i)>=0) continue;
        const char *src=jf_nested_src(f,i);
        if (!src) continue;
        if (!checked) {
            if (!jf_nested_parent(f)) { f->nested_cursor=d->count; return 0; }
            checked=1;
        }
        int live=0;
        for (int k=0;k<f->nnested;k++) {
            if (!f->nested[k].html) continue;
            if (!jf_inert(d,f->nested[k].node)) { live++; continue; }
            free(f->nested[k].html);
            f->nested[k].html=0;
            f->nested[k].node=-1;
        }
        if (live>=JF_PREVIEWS) return 0;
        /* Bound URL parsing too. A rejected address must not be retried
           by every unrelated change to the containing document. */
        f->nested[f->nnested++].node=i;
        if (!jf_resource_begin(f,src,JF_NESTED,i)) continue;
        jf_change(f);
        return 1;
    }
    return 0;
}

/* A nested response never becomes a script realm or a source of
   subrequests. Enforce policy before passing any markup to the painter. */
static void jf_nested_reply(jframe *f,const jd_reply *r) {
    int k=f->nnested-1;
    f->bytes+=r->len;
    if (k<0 || r->len>JF_NESTED_BYTES || !r->head || r->hlen<=0 ||
        !w_starts_fold(r->type,"text/html") ||
        (r->type[9] && r->type[9]!=';' && r->type[9]!=' ') ||
        !jf_nested_src(f,f->nested[k].node) || !jf_nested_parent(f)) return;
    int rules=jf_preview_rules(r->head,r->hlen);
    if (rules<0 || !jf_resource_origin(f,r->url)) return;
    char policy[32],extra[4];
    if (wh_header(r->head,r->hlen,"content-disposition",policy,sizeof(policy)) ||
        wh_header_nth(r->head,r->hlen,"content-type",extra,sizeof(extra),1)) return;
    if (wh_header(r->head,r->hlen,"x-frame-options",policy,sizeof(policy)) &&
        (!w_same_fold(policy,"sameorigin") ||
         wh_header_nth(r->head,r->hlen,"x-frame-options",extra,sizeof(extra),1))) return;
    char *html=malloc(r->len+1);
    if (!html) return;
    memcpy(html,r->body,r->len);
    html[r->len]=0;
    f->nested[k].block_embeds=rules&(JF_NO_OBJECT|JF_SELF_BASE);
    f->nested[k].html=html;
}

static int jf_resources(jframe *f) {
    return jf_pictures(f) || jf_nested_begin(f);
}

static void jf_resource_due(jval arg) {
    for (int i=0;i<JF_MAX;i++) {
        jframe *f=jf_list+i;
        if (!f->resource_due || f->serial!=(unsigned)arg.num || f->stale) continue;
        f->resource_due=0;
        if (!jd_connected_deep(f->el)) {jf_drop(f);return;}
        if (!f->request) jf_resources(f);
        return;
    }
}

static void jf_run(jframe *f) {
    if (f->phase==2) return;
    ddoc *d=f->tree;
    while (f->cursor<f->parser_end) {
        int i=f->cursor++;
        const dnode *el=&d->nodes[i];
        if (el->kind!=DN_ELEMENT || (el->tag!=T_SCRIPT && el->tag!=T_LINK)) continue;
        const char *type=dom_attr(d,i,"type");
        if (jf_inert(d,i)) continue;
        if (el->tag==T_LINK) {
            const char *rel=dom_attr(d,i,"rel"), *href=dom_attr(d,i,"href"), *media=dom_attr(d,i,"media");
            if (href && *href && rel && w_same_fold(rel,"stylesheet") &&
                (!type || !*type || w_same_fold(type,"text/css")) &&
                (!media || !*media || w_same_fold(media,"screen") || w_same_fold(media,"all")) &&
                !dom_attr(d,i,"integrity") && !dom_attr(d,i,"disabled") &&
                jf_resource_begin(f,href,JF_STYLE,i)) return;
            continue;
        }
        if (!f->scriptable || f->scripts>=JF_SCRIPTS || f->cpu>=50 ||
            (type && *type && !w_same_fold(type,"text/javascript") &&
             !w_same_fold(type,"application/javascript"))) continue;
        f->scripts++;
        const char *src=dom_attr(d,i,"src");
        if (src) {
            if (!*src || dom_attr(d,i,"integrity")) continue;
            if (dom_attr(d,i,"defer") && !dom_attr(d,i,"async")) {
                f->deferred[f->ndeferred++]=i;
            } else if (jf_resource_begin(f,src,JF_SCRIPT,i)) return;
            continue;
        }
        if (el->first<0 || d->nodes[el->first].kind!=DN_TEXT || d->nodes[el->first].text<0) continue;
        const char *code=d->arena+d->nodes[el->first].text;
        jf_execute(f,i,code,w_len(code));
    }
    /* Deferred classic scripts see the interactive document. The queue
       survives asynchronous requests and runs once, in document order.
       Recheck eligibility because earlier scripts can remove nodes. */
    if (!f->phase) {
        f->phase=1;
        jf_notify(f,"readystatechange",-1);
    }
    while (f->next_deferred<f->ndeferred && f->cpu<50) {
        int i=f->deferred[f->next_deferred++];
        const char *src=dom_attr(d,i,"src");
        if (!src || !*src || jf_inert(d,i) || dom_attr(d,i,"integrity")) continue;
        if (jf_resource_begin(f,src,JF_SCRIPT,i)) return;
    }
    if (!f->dom_ready) {
        f->dom_ready=1;
        jf_notify(f,"DOMContentLoaded",-1);
    }
    if (jf_resources(f)) return;
    f->phase=2;
    jf_notify(f,"readystatechange",-1);
    jf_notify(f,"load",-1);
}

static void jf_parse(jframe *f, const char *text, int len) {
    if (!text || len<=0 || len>JF_BYTES) return;
    ddoc *d=(ddoc *)map(sizeof(ddoc),PROT_READ|PROT_WRITE);
    f->mapped=d!=0;
    if (!d) d=(ddoc *)malloc(sizeof(ddoc));
    if (!d) return;
    dom_use_arena(d,0,0);
    dom_parse(d,text,len);
    dom_html_parts(d);
    if (d->overflowed || d->count>8192) {
        if (f->mapped) unmap(d,sizeof(ddoc)); else free(d);
        f->mapped=0;
        return;
    }
    f->tree=d;
    f->revision++;
    jd_touched();
    if (jf_network_ok(f->url) || (jf_creator_allows_inline() && !jf_meta_policy(jd_doc) &&
                                  !jd_attr(f->el,"csp"))) {
        if (jf_meta_policy(d)) return;
        f->scriptable=jf_allows(f->el,"allow-scripts");
        f->parser_end=d->count;
    }
}

static int jf_network_ok(const char *url) {
    return url && (w_starts_fold(url,"https://") ||
        (w_starts_fold(url,"http://") && !w_starts_fold(jd_address,"https://")));
}

/* A narrow subset for self-contained documents. This realm has no
   fetch, workers, nested browsing contexts or media loader. Disable even
   the same-origin script and stylesheet loaders under this policy. Require
   explicit permission for inline styles and scripts, including eval. Reject
   nonces, hashes, duplicates and any unfamiliar directive or source. */
static int jf_inline_policy(const char *p) {
    enum { SCRIPT=0, STYLE=1, LAST_INLINE=4, INLINE_OK=1, EVAL_OK=2, NONE=1u<<8 };
    static const char *const names[]={
        "script-src","style-src","script-src-elem","style-src-elem","style-src-attr",
        "default-src","connect-src","img-src","media-src","base-uri","worker-src",
        "manifest-src","object-src","font-src","frame-src"
    };
    static const char *const sources[]={
        "'unsafe-inline'","'unsafe-eval'","'wasm-unsafe-eval'","'self'","'report-sample'",
        "https:","blob:","data:","'none'"
    };
    unsigned seen=0;
    while (*p) {
        while (*p==' ' || *p=='\t' || *p==';') p++;
        if (!*p) break;
        int dir=-1;
        unsigned flags=0;
        while (*p && *p!=';') {
            const char *word=p;
            while (*p && *p!=';' && *p!=' ' && *p!='\t') p++;
            int len=p-word, i=0;
            const char *const *words=dir<0 ? names : sources;
            int count=dir<0 ? sizeof(names)/sizeof(names[0]) : sizeof(sources)/sizeof(sources[0]);
            while (i<count && (w_len(words[i])!=len || !w_starts_fold(word,words[i]))) i++;
            if (i==count) return 0;
            if (dir<0) {
                if (seen & (1u<<i)) return 0;
                seen|=1u<<i;
                dir=i;
            } else flags|=1u<<i;
            while (*p==' ' || *p=='\t') p++;
        }
        if (!flags || ((flags&NONE) && flags!=NONE)) return 0;
        if (dir<=LAST_INLINE && !(flags&INLINE_OK)) return 0;
        if (dir==SCRIPT && !(flags&EVAL_OK)) return 0;
    }
    return (seen&(1u<<SCRIPT)) && (seen&(1u<<STYLE));
}

static int jf_child_policy(jframe *f,const char *head,int len) {
    char buf[1536],second[4];
    const char *name="content-security-policy";
    if (!head || !wh_header(head,len,name,buf,sizeof(buf))) return 1;
    if (w_len(buf)==(int)sizeof(buf)-1 || wh_header_nth(head,len,name,second,sizeof(second),1)) return 0;
    if (!jf_clean_headers(head,len)) return 0;
    /* Only one ancestor exists here. A sole wildcard directive permits
       a network parent but never a file or opaque origin. */
    if (w_starts_fold(buf,"frame-ancestors")) {
        const char *p=buf+15;
        if (*p!=' ' && *p!='\t') return 0;
        while (*p==' ' || *p=='\t') p++;
        if (*p!='*') return 0;
        p++;
        while (*p==' ' || *p=='\t' || *p==';') p++;
        return !*p && (w_starts_fold(f->parent,"https://") || w_starts_fold(f->parent,"http://"));
    }
    if (!jf_inline_policy(buf)) return 0;
    f->inline_only=1;
    return 1;
}

/* A resource may have redirected. Use the final URL for message origins.
   Decline restrictive policies that the child renderer cannot enforce. */
static void jf_accept(jframe *f, const jd_reply *r) {
    if (r->status!=200 || !r->body || !r->type || !w_starts_fold(r->type,"text/html") ||
        (r->type[9] && r->type[9]!=';' && r->type[9]!=' ') || !jf_network_ok(r->url) || !jf_permits(r->url)) return;
    char value[128],second[4];
    if (!jf_child_policy(f,r->head,r->hlen)) return;
    int same=r->head && wh_header(r->head,r->hlen,"x-frame-options",value,sizeof(value));
    if (same && (!w_same_fold(value,"sameorigin") || f->opaque ||
        wh_header_nth(r->head,r->hlen,"x-frame-options",second,sizeof(second),1))) return;
    jurl *u=(jurl *)malloc(sizeof(jurl));
    if (!u || !ju_parse(r->url,0,u)) {free(u);return;}
    jstr *origin=ju_origin(&jd_J,u);
    free(u);
    if (!origin || origin->len>=sizeof(f->origin) || w_len(r->url)>=(int)sizeof(f->url)) return;
    if (same && !js_str_is(origin,f->parent)) return;
    w_copy(f->url,sizeof(f->url),r->url,sizeof(f->url));
    w_copy(f->origin,sizeof(f->origin),f->opaque?"null":origin->s,sizeof(f->origin));
    if (r->head) wh_header(r->head,r->hlen,"referrer-policy",f->refpol,sizeof(f->refpol));
    jf_parse(f,r->body,r->len);
    if (f->tree && !f->opaque && !w_same(f->origin,"null") && w_same(f->origin,f->parent)) {
        jval args[]={js_from_str(js_str_n(&jd_J,r->body,r->len)),jd_str("text/html")};
        jval mirror=nat_parser_parse(&jd_J,js_undef(),args,2);
        if (jd_J.sig!=JS_OK) {jd_J.sig=JS_OK;return;}
        if (js_is_obj(mirror)) {
            f->mirror=jd_node_of(mirror);
            jd_keep(jd_wrap[f->el],jd_k_fdoc,mirror);
            jd_keep(f->proxy,js_str(&jd_J,"document"),mirror);
            jd_attach_frame_view(f->proxy,jd_wrap[f->el],mirror.obj);
        }
    }
}

static void jf_poll(jval arg) {
    for (int i=0;i<JF_MAX;i++) {
        jframe *f=&jf_list[i];
        if (!f->serial || f->serial!=(unsigned)arg.num || f->stale || !f->request) continue;
        if (!jd_connected_deep(f->el)) {jf_drop(f);return;}
        jd_reply r={0};
        int done=(jf_ask_poll?jf_ask_poll:jd_ask_poll)(f->request-1,&r);
        if (!done && jd_later_native(jf_poll,arg,1)) return;
        int loaded=0;
        if (done>0 && !f->external) jf_accept(f,&r);
        else if (done>0 && r.status==200 && r.body && r.len>0 && r.len<=JF_BYTES-f->bytes &&
                 r.type && jf_resource_origin(f,r.url)) {
            if (f->external==JF_NESTED) {
                jf_nested_reply(f,&r);
            } else if (f->external==JF_IMAGE) {
                jf_picture *pic=&f->images[f->nimages-1];
                f->bytes+=r.len;
                if (w_starts_fold(r.type,"image/") && jf_picture_current(f,pic) &&
                    !jf_inert(f->tree,pic->node))
                    loaded=jf_picture_take(f,pic,r.body,r.len);
            } else if (f->external==JF_STYLE) {
                if (w_starts_fold(r.type,"text/css") && (!r.type[8] || r.type[8]==';' || r.type[8]==' ')) {
                    char *text=malloc(r.len+1);
                    if (text) {
                        memcpy(text,r.body,r.len);
                        text[r.len]=0;
                        f->sheets[f->nsheets-1]=text;
                        f->bytes+=r.len;
                        f->revision++;
                        jd_dirty=1;
                    }
                }
            } else {
                const char *mime[]={"text/javascript","application/javascript","application/ecmascript","text/ecmascript"};
                for (int k=0;k<4;k++) if (w_starts_fold(r.type,mime[k])) {
                    char end=r.type[w_len(mime[k])];
                    if (!end || end==';' || end==' ') {
                        f->bytes+=r.len;
                        jf_execute(f,f->requested_script,r.body,r.len);
                        loaded=1;
                    }
                    break;
                }
            }
        }
        if (!f->external && !f->tree) {
            /* Keep the same reserved rectangle and load event for failed
               subdocuments. No response text or status crosses into JS. */
            f->unavailable=done<=0 ? -1 : r.status>=400 && r.status<600 ? r.status : -2;
            jd_dirty=1;
        }
        jd_ask_end(f->request-1);
        f->request=0;
        if (f->external==JF_SCRIPT) jf_notify(f,loaded?"load":"error",f->requested_script);
        if (f->external==JF_IMAGE) jf_picture_finish(f,&f->images[f->nimages-1],loaded);
        if (f->external==JF_NESTED && f->nnested) {
            int node=f->nested[f->nnested-1].node;
            /* Loading a restricted page must not reveal the reason or
               response status to the document that embedded it. */
            jf_change(f);
            if (jf_nested_src(f,node)) jf_notify(f,"load",node);
            else if (node>=0) jf_nested_forget(f,node);
        }
        f->external=0;
        if (f->phase==2) {
            /* Later resource changes must not fire another document load. */
            jf_resources(f);
            return;
        }
        if (f->parser_end) jf_run(f);
        if (!f->request) jd_frame_ready(f->el);
        return;
    }
}

/* The browser has fewer live connections than frame slots. A full queue
   (-1) means no request was sent. Wait for capacity, never replay an HTTP
   failure. Serial numbers protect against a navigation reusing this slot. */
static void jf_retry(jval arg);
static int jf_navigate(jframe *f) {
    int id=jf_fetch_start ? jf_fetch_start(f,f->url,0,f->el,JF_BYTES) :
        jd_ask_start("GET",f->url,0,0,0,"",JF_BYTES);
    jd_dirty=1;
    if (id==-1 && jf_fetch_start && f->waiting<150 &&
        jd_later_native(jf_retry,js_num(f->serial),2)) {
        f->waiting++;
        return 1;
    }
    f->waiting=0;
    if (id>=0) {
        f->request=id+1;
        if (jd_later_native(jf_poll,js_num(f->serial),1)) return 1;
        jd_ask_end(id);
        f->request=0;
    }
    f->unavailable=-1;
    return 0;
}

static void jf_retry(jval arg) {
    for (int i=0;i<JF_MAX;i++) {
        jframe *f=&jf_list[i];
        if (!f->waiting || f->serial!=(unsigned)arg.num || f->stale) continue;
        if (!jd_connected_deep(f->el)) {jf_drop(f);return;}
        if (!jf_navigate(f)) jd_frame_ready(f->el);
        return;
    }
}

static int jf_start(int x, jobj *proxy) {
    const char *markup=jd_attr(x,"srcdoc"), *src=jd_attr(x,"src");
    jval written=jd_kept(jd_wrap[x],jf_markup);
    if (written.t==JS_STR) markup=written.str->s;
    if (!markup && (!src || !*src || !jd_ask_start || !jd_ask_poll || !jd_ask_end)) return 0;
    if (!markup && jf_player && jf_player(jd_doc,x)) return 0;
    jstr *url=markup ? 0 : jd_resolve_str(&jd_J,src);
    if (!markup && (!url || url->len>=URL_TEXT || !jf_network_ok(url->s) || !jf_permits(url->s))) return 0;
    jframe *f=0;
    for (int i=0;i<JF_MAX;i++) if (!jf_list[i].serial) { f=&jf_list[i];break; }
    if (!f || !proxy) return 0;
    jstr *parent=jd_page_origin(&jd_J);
    if (!parent || parent->len>=URL_TEXT) return 0;
    f->serial=++jf_seq;
    f->slot=-1;
    f->el=x;
    f->opaque=!jf_allows(x,"allow-same-origin");
    f->proxy=proxy;
    w_copy(f->parent,URL_TEXT,parent->s,URL_TEXT);
    w_copy(f->url,URL_TEXT,written.t==JS_STR?"about:blank":markup?"about:srcdoc":url->s,URL_TEXT);
    if (markup) {
        if (!f->opaque) f->mirror=jd_node_of(jd_kept(jd_wrap[x],jd_k_fdoc));
        w_copy(f->origin,URL_TEXT,f->opaque?"null":parent->s,URL_TEXT);
        jf_parse(f,markup,w_len(markup));
        if (f->parser_end) jf_run(f);
        return f->request!=0;
    }
    return jf_navigate(f);
}
