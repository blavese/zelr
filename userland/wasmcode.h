/* WebAssembly code sections. The JS front end handles module sections,
 * linking and JS objects. Only this decoder creates the private instruction
 * stream. No page byte is executed directly, even after reentry from JS.
 * All counts, type indices and control targets are checked before use. */
#pragma once

enum { WC_I=127, WC_L=126, WC_F=125, WC_D=124, WC_V=123, WC_FUNC=112, WC_EXTERN=111,
       WC_LOCALS=1024, WC_VALUES=1024, WC_LABELS=512, WC_PARAMS=32,
       WC_STACK=16384, WC_DEPTH=256, WC_LIMIT=1048576 };
typedef union {
    jval ref;
    u64 q, longs[2];
    i64 l;
    u32 i, words[4];
    u16 halves[8];
    int s;
    u8 bytes[16];
    float f, floats[4];
    double d, doubles[2];
} wc_value;
typedef struct { u8 n, ret, arg[WC_PARAMS]; } wc_sig;
_Static_assert(sizeof(wc_sig)==34, "jswasm.h uses 34 bytes per function signature");
typedef struct { u32 pc, end; u16 type, locals, peak; u8 calls; } wc_fn;
typedef struct { u16 op, base; u32 x; } wc_ins;
typedef struct {
    u32 count, imports, types, len, cap;
    int references;
    wc_sig *sig;
    wc_fn *fn;
    wc_ins *code;
} wc_mod;

typedef struct {
    u32 start, link;
    u16 base;
    u8 kind, result, dead, other;
} wc_block;
typedef struct {
    wc_mod *m;
    const u8 *p, *end;
    int bad, memory, table, data;
    u32 elements;
    const u8 *declared, *element_types;
    u32 ng, sp, depth;
    u8 globals[1024], locals[WC_LOCALS], stack[WC_VALUES];
    wc_block labels[WC_LABELS];
} wc_decoder;

static u8 wc_byte(wc_decoder *r) {
    if (r->p >= r->end) { r->bad=1; return 0; }
    return *r->p++;
}

static u64 wc_leb(wc_decoder *r, int bits, int sign) {
    u64 v=0;
    for (int shift=0; shift<bits; shift+=7) {
        u8 c=wc_byte(r);
        int remain=bits-shift;
        if (remain<7) {
            int limit=1<<(remain-sign);
            if (c>=128 || (c>=limit && (!sign || c<128-limit))) r->bad=1;
        }
        v|=(u64)(c&127)<<shift;
        if (c<128) {
            if (sign && (c&64) && shift<57) v|=~0ull<<(shift+7);
            return v;
        }
    }
    r->bad=1;
    return 0;
}
static u32 wc_u(wc_decoder *r) { return (u32)wc_leb(r,32,0); }
/* Validate a name in the supplied view, then copy it once into the
   realm that is compiling the module. WebAssembly names permit NUL and
   a leading BOM, but not lone surrogates or malformed UTF-8. */
static jstr *wc_name_text(jctx *J,const char *name,u32 len) {
    if (!len) return js_str(J,"");
    if (!js_charge(J,(len+31)/32)) return 0;
    for (u32 i=0;i<len;) {
        if ((u8)name[i]<128) { i++; continue; }
        u32 cp, width=js_uchar(name+i,len-i,&cp);
        if (width==1 || (cp>=0xd800 && cp<=0xdfff)) return 0;
        i+=width;
    }
    return js_str_n(J,name,len);
}

static jval wc_name(jctx *J, jval self, jval *a, int n) {
    (void)self;
    const u8 *src;
    u32 size;
    if (n!=3 || !tx_bytes_of(a[0],&src,&size) || size>2097152 ||
        a[1].t!=JS_NUM || a[2].t!=JS_NUM) return js_undef();
    double offset=a[1].num, length=a[2].num;
    if (!(offset>=0 && offset<=size && length>=0 && length<=4096 && length<=size-offset) ||
        offset!=(u32)offset || length!=(u32)length) return js_undef();
    jstr *key=wc_name_text(J,(const char *)src+(u32)offset,(u32)length);
    return key ? js_from_str(key) : js_undef();
}

/* The decoder is limited to a single section. Never let a name use
   bytes from the section that follows, even if its length is valid. */
static jstr *wc_read_name(jctx *J,wc_decoder *r) {
    u32 len=wc_u(r);
    if (r->bad || len>4096 || len>(u32)(r->end-r->p)) return 0;
    jstr *name=wc_name_text(J,(const char *)r->p,len);
    r->p+=len;
    return name;
}

static const char *const wc_kinds[]={"function","table","memory","global"};

/* Decode the bounded export section in order. Compare full strings for
   duplicates, including embedded NULs, and use the actual index space for
   each kind. No property lookup on a page-supplied prototype is needed. */
static jval wc_exports(jctx *J,jval self,jval *a,int n) {
    (void)self;
    const u8 *src;
    u32 size, bounds[5];
    static const u32 caps[]={1024,16384,1,1,1024};
    if (n!=6 || !tx_bytes_of(a[0],&src,&size) || size>2097152) return js_undef();
    for (int i=0;i<5;i++) {
        if (a[i+1].t!=JS_NUM) return js_undef();
        double v=a[i+1].num;
        if (!(v>=0 && v<=caps[i]) || v!=(u32)v) return js_undef();
        bounds[i]=(u32)v;
    }
    u32 count=bounds[0];
    if (size<count*3 || !js_charge(J,8*count)) return js_undef();
    jobj *out=js_array(J), *seen=js_object_with(J,JO_PLAIN,0);
    if (!out || !seen) return js_undef();
    wc_decoder *r=malloc(sizeof(*r));
    if (!r) { js_out_of_memory(J); return js_undef(); }
    r->p=src; r->end=src+size; r->bad=0;
    for (u32 i=0;i<count;i++) {
        jstr *name=wc_read_name(J,r);
        if (!name || js_find(seen,name)) break;
        u8 kind=wc_byte(r);
        u32 id=wc_u(r);
        if (r->bad || kind>=4 || id>=bounds[1+kind]) break;
        if (!js_put_prop(J,seen,name,js_bool(1))) break;
        jobj *entry=js_object_with(J,JO_PLAIN,0);
        if (!entry) break;
        js_set(J,entry,"name",js_from_str(name));
        js_set(J,entry,"kind",js_from_str(js_str(J,wc_kinds[kind])));
        js_set(J,entry,"id",js_num(id));
        if (J->sig!=JS_OK) break;
        js_arr_push(J,out,js_from_obj(entry));
        if (J->sig!=JS_OK) break;
    }
    int ok=out->len==count && !r->bad && r->p==r->end && J->sig==JS_OK;
    free(r);
    return ok ? js_from_obj(out) : js_undef();
}

/* Decode type indices, or one-based function slots in element segments.
   Mark declarations in this pass so the JS reader need not revisit every
   table entry. A global.get needs per-instance binding: return null to
   retry the segment with the expression reader. The validated prefix has
   the same slot values and declarations on both paths. */
static jval wc_indices(jctx *J, jval self, jval *a, int n) {
    (void)self;
    const u8 *src;
    u32 size;
    if (n!=5 || !tx_bytes_of(a[0],&src,&size) || size>2097152 ||
        !js_is_obj(a[1]) || a[1].obj->kind!=JO_TYPED ||
        a[2].t!=JS_NUM || a[4].t!=JS_NUM) return js_undef();
    jtyped *out=a[1].obj->internal;
    u32 limit=js_d_to_i32(a[2].num), expr=js_d_to_i32(a[4].num);
    if (!out || out->type!=TA_U16 || out->len>16384 || limit>16384 ||
        (expr && expr!=WC_FUNC && expr!=WC_EXTERN)) return js_undef();
    u8 *declared=0;
    if (a[3].t!=JS_UNDEF) {
        if (!js_is_obj(a[3]) || a[3].obj->kind!=JO_TYPED) return js_undef();
        jtyped *flags=a[3].obj->internal;
        if (!flags || flags->type!=TA_U8 || flags->len!=limit) return js_undef();
        declared=ta_bytes(flags->buf)+flags->off;
    } else if (expr) return js_undef();
    wc_decoder *r=malloc(sizeof(*r));
    if (!r) { js_out_of_memory(J); return js_undef(); }
    r->p=src; r->end=src+size; r->bad=0;
    u8 *dst=ta_bytes(out->buf)+out->off;
    for (u32 i=0;i<out->len;i++) {
        if (expr) {
            u8 op=wc_byte(r);
            if (op==35) { free(r); return js_null(); }
            if (op==208) {
                if (wc_byte(r)!=expr || wc_byte(r)!=11) { r->bad=1; break; }
                dst[2*i]=dst[2*i+1]=0;
                continue;
            }
            if (op!=210 || expr!=WC_FUNC) { r->bad=1; break; }
        }
        u32 index=wc_u(r);
        if (r->bad || index>=limit || (expr && wc_byte(r)!=11)) { r->bad=1; break; }
        if (declared) { declared[index]=1; index++; }
        dst[2*i]=(u8)index;
        dst[2*i+1]=(u8)(index>>8);
    }
    jval result=r->bad?js_undef():js_num(r->p-src);
    free(r);
    return result;
}

/* A compiled program commonly carries hundreds of constant data records.
   Recognize the complete form or leave it to the full section reader.
   Recheck all ranges before writing even one byte of an imported memory. */
static jval wc_data(jctx *J, jval self, jval *a, int n) {
    (void)self;
    const u8 *src;
    u32 size;
    if ((n!=2 && n!=3) || !tx_bytes_of(a[0],&src,&size) || size>2097152 ||
        a[1].t!=JS_NUM) return js_bool(0);
    u32 count=js_d_to_i32(a[1].num), capacity=0;
    if (count>1024) return js_bool(0);
    u8 *dst=0;
    if (n==3) {
        if (!js_is_obj(a[2]) || a[2].obj->kind!=JO_BUFFER) return js_bool(0);
        dst=ta_bytes(a[2].obj); capacity=ta_buflen(a[2].obj);
        if (!dst || ((u64)dst+capacity>(u64)src && (u64)src+size>(u64)dst)) return js_bool(0);
    }
    wc_decoder *r=malloc(sizeof(*r));
    if (!r) { js_out_of_memory(J); return js_bool(0); }
    int ok=1;
    for (int pass=0;ok && pass<=(dst!=0);pass++) {
        r->p=src; r->end=src+size; r->bad=0;
        for (u32 i=0;i<count;i++) {
            u32 mode=wc_u(r);
            if ((mode!=0 && (mode!=2 || wc_u(r)!=0)) || wc_byte(r)!=65) { ok=0; break; }
            u32 off=(u32)wc_leb(r,32,1);
            if (wc_byte(r)!=11) { ok=0; break; }
            u32 len=wc_u(r);
            if (r->bad || len>(u32)(r->end-r->p) || (dst && (u64)off+len>capacity)) {
                ok=0; break;
            }
            if (pass && len) memcpy(dst+off,r->p,len);
            r->p+=len;
        }
        if (r->p!=r->end) ok=0;
    }
    free(r);
    return js_bool(ok);
}

static int wc_ref_type(u32 t) { return t==WC_FUNC || t==WC_EXTERN; }
static int wc_type(u32 t) { return t>=WC_V && t<=WC_I; }
/* Pack the type section directly into the decoder's signature format.
   Read even unused signatures, including modules without a code section.
   The JS boundary supports scalar and reference types, not SIMD lanes. */
static int wc_signature_type(u8 t) {
    return (t>=WC_D && t<=WC_I) || wc_ref_type(t);
}
/* Imports describe existing objects. They do not have table initializers.
   Remember the difference between a missing maximum and an explicit one. */
static jobj *wc_limits(jctx *J,wc_decoder *r,int table) {
    u8 type=table ? wc_byte(r) : 0;
    if (table && !wc_ref_type(type)) return 0;
    u8 flags=wc_byte(r);
    if (flags>1) return 0;
    u32 min=wc_u(r);
    u32 max=flags ? wc_u(r) : (table ? 0xffffffffu : 65536);
    if (r->bad || min>max || (table ? min>16384 : max>65536)) return 0;
    jobj *spec=js_object_with(J,JO_PLAIN,0);
    if (!spec) return 0;
    js_set(J,spec,"initial",js_num(min));
    if (flags) js_set(J,spec,"maximum",js_num(max));
    if (table) js_set(J,spec,"element",js_from_str(js_str(J,type==WC_FUNC?"anyfunc":"externref")));
    return spec;
}

/* Preserve declaration order and allow repeated names. Only parse the
   descriptors here. Instance construction still performs each observable
   namespace and field lookup, including repeated getters, in that order. */
static jval wc_imports(jctx *J,jval self,jval *a,int n) {
    (void)self;
    const u8 *src;
    u32 size;
    if (n!=3 || !tx_bytes_of(a[0],&src,&size) || size>2097152) return js_undef();
    for (int i=1;i<=2;i++)
        if (a[i].t!=JS_NUM || !(a[i].num>=0 && a[i].num<=1024) ||
            a[i].num!=(u32)a[i].num) return js_undef();
    u32 count=(u32)a[1].num, types=(u32)a[2].num;
    if (size<count*4 || !js_charge(J,12*count)) return js_undef();
    jobj *out=js_object_with(J,JO_PLAIN,0), *list=js_array(J);
    jobj *functions=js_array(J), *globals=js_array(J), *table=0, *memory=0;
    if (!out || !list || !functions || !globals) return js_undef();
    wc_decoder *r=malloc(sizeof(*r));
    if (!r) { js_out_of_memory(J); return js_undef(); }
    r->p=src; r->end=src+size; r->bad=0;
    for (u32 i=0;i<count;i++) {
        jstr *module=wc_read_name(J,r);
        if (!module) break;
        jstr *name=wc_read_name(J,r);
        if (!name) break;
        u8 kind=wc_byte(r);
        if (kind>3 || r->bad) break;
        u32 index=0;
        if (!kind) {
            u32 type=wc_u(r);
            if (r->bad || type>=types) break;
            index=functions->len;
            js_arr_push(J,functions,js_num(type));
        } else if (kind==1) {
            if (table || !(table=wc_limits(J,r,1))) break;
        } else if (kind==2) {
            if (memory || !(memory=wc_limits(J,r,0))) break;
        } else {
            u8 type=wc_byte(r);
            u8 mut=wc_byte(r);
            if (r->bad || !wc_signature_type(type) || mut>1) break;
            index=globals->len;
            jobj *spec=js_object_with(J,JO_PLAIN,0);
            if (!spec) break;
            js_set(J,spec,"type",js_num(type));
            js_set(J,spec,"mutable",js_num(mut));
            js_set(J,spec,"imported",js_bool(1));
            js_arr_push(J,globals,js_from_obj(spec));
        }
        if (J->sig!=JS_OK) break;
        jobj *entry=js_object_with(J,JO_PLAIN,0);
        if (!entry) break;
        js_set(J,entry,"module",js_from_str(module));
        js_set(J,entry,"name",js_from_str(name));
        js_set(J,entry,"kind",js_from_str(js_str(J,wc_kinds[kind])));
        js_set(J,entry,"id",js_num(index));
        if (J->sig!=JS_OK) break;
        js_arr_push(J,list,js_from_obj(entry));
        if (J->sig!=JS_OK) break;
    }
    int ok=list->len==count && !r->bad && r->p==r->end && J->sig==JS_OK;
    free(r);
    if (!ok) return js_undef();
    js_set(J,out,"list",js_from_obj(list));
    js_set(J,out,"functions",js_from_obj(functions));
    js_set(J,out,"globals",js_from_obj(globals));
    js_set(J,out,"table",table ? js_from_obj(table) : js_null());
    js_set(J,out,"memory",memory ? js_from_obj(memory) : js_null());
    return J->sig==JS_OK ? js_from_obj(out) : js_undef();
}

static jval wc_types(jctx *J, jval self, jval *a, int n) {
    (void)self;
    const u8 *src;
    u32 size;
    if (n!=2 || !tx_bytes_of(a[0],&src,&size) || size>2097152 || a[1].t!=JS_NUM ||
        !(a[1].num>=0 && a[1].num<=1024) || a[1].num!=(u32)a[1].num) return js_undef();
    u32 count=(u32)a[1].num;
    if (size<count*3 || !js_charge(J,count+(size+31)/32)) return js_undef();
    jobj *out=ta_alloc(J,TA_U8,count*sizeof(wc_sig));
    if (!out) return js_undef();
    wc_sig *types=(wc_sig *)ta_bytes(((jtyped *)out->internal)->buf);
    wc_decoder *r=malloc(sizeof(*r));
    if (!r) { js_out_of_memory(J); return js_undef(); }
    r->p=src; r->end=src+size; r->bad=0;
    for (u32 i=0;i<count && !r->bad;i++) {
        if (wc_byte(r)!=0x60) { r->bad=1; break; }
        u32 params=wc_u(r);
        if (r->bad || params>WC_PARAMS) { r->bad=1; break; }
        types[i].n=(u8)params;
        for (u32 k=0;k<params;k++) {
            u8 t=wc_byte(r);
            if (!wc_signature_type(t)) { r->bad=1; break; }
            types[i].arg[k]=t;
        }
        if (r->bad) break;
        u32 results=wc_u(r);
        if (results>1) { r->bad=1; break; }
        types[i].ret=results ? wc_byte(r) : 0;
        if (results && !wc_signature_type(types[i].ret)) r->bad=1;
    }
    int ok=!r->bad && r->p==r->end;
    free(r);
    return ok ? js_from_obj(out) : js_undef();
}

static void wc_push(wc_decoder *r, u8 type) {
    if (r->sp>=WC_VALUES) r->bad=1;
    else r->stack[r->sp++]=type;
}
static u8 wc_pop(wc_decoder *r, u8 type) {
    wc_block *b=&r->labels[r->depth-1];
    if (r->sp<=b->base) {
        if (!b->dead) r->bad=1;
        return type;
    }
    u8 t=r->stack[--r->sp];
    if (type && t && t!=type) r->bad=1;
    return t?t:type;
}
static void wc_dead(wc_decoder *r) {
    wc_block *b=&r->labels[r->depth-1];
    r->sp=b->base;
    b->dead=1;
}

/* Branches with the same destination are threaded through x until the
   decoder closes the label. The high bit of base preserves a return value. */
static void wc_target(wc_mod *m, wc_block *b, wc_ins *i, int preserve) {
    i->base=b->base|(preserve?0x8000:0);
    if (b->kind==3) i->x=b->start;
    else { i->x=b->link; b->link=(u32)(i-m->code)+1; }
}
static void wc_patch(wc_mod *m, wc_block *b) {
    while (b->link) {
        wc_ins *i=&m->code[b->link-1];
        b->link=i->x;
        i->x=m->len;
    }
}

static const u8 wc_align[]={2,3,2,3,0,0,1,1,0,0,1,1,2,2,2,3,2,3,0,1,0,1,2};
static const u8 wc_in[]={126,125,125,124,124,127,127,125,125,124,124,127,127,
                         126,126,124,127,127,126,126,125,125,124,127,126};
static const u8 wc_lane_type[]={127,127,127,126,125,124};
static const u8 wc_lane_width[]={1,2,4,8,4,8};

/* SIMD uses the same stack discipline for all integer lane widths.
   Keep the operand count in the decoded instruction. Reserved opcodes
   must fail validation rather than falling through to a nearby operation. */
enum { WV_BAD, WV_UNARY, WV_BINARY, WV_SHIFT, WV_REDUCE };
static int wc_lane_op(u32 op) {
    if (op==14 || (op>=35 && op<=64)) return WV_BINARY;
    if (op<94 || op>223) return WV_BAD;
    if (op<=95 || (op>=103 && op<=106) || op==116 || op==117 || op==122 || op==148 ||
        (op>=124 && op<=127)) return WV_UNARY;
    if (op==130 || op==186 || (op>=214 && op<=219)) return WV_BINARY;
    switch (op&31) {
    case 0: case 1: return WV_UNARY;
    case 2: return op==98?WV_UNARY:WV_BAD;
    case 3: case 4: return WV_REDUCE;
    case 5: case 6: case 15: case 16: case 18: case 19: case 27:
        return op<160?WV_BINARY:WV_BAD;
    case 7: case 8: case 9: case 10: return WV_UNARY;
    case 11: case 12: case 13: return WV_SHIFT;
    case 14: case 17: case 21: case 22: case 23: case 24: case 25:
    case 28: case 29: case 30: case 31: return WV_BINARY;
    default: return WV_BAD;
    }
}

static int wc_simd(wc_decoder *r, wc_ins *i) {
    u32 op=wc_u(r);
    wc_mod *m=r->m;
    /* Relaxed SIMD permits the ordinary, deterministic operation for
       swizzle, saturating truncation, bit selection and Q15 multiply.
       Lower these at decode time so the stack and bounds checks agree.
       Pseudo-min/max select one input even for NaNs and signed zeros. */
    if (op>0x113) return 0;
    if (op==0x100) op=14;
    else if (op>=0x101 && op<=0x104) op=op<0x103?248+op-0x101:252+op-0x103;
    else if (op>=0x109 && op<=0x10c) op=82;
    else if (op>=0x10d && op<=0x110) op=op<0x10f?234+op-0x10d:246+op-0x10f;
    else if (op==0x111) op=130;
    i->op=256+op;
    if (op>255) {
        if (op!=0x112) wc_pop(r,WC_V);
        wc_pop(r,WC_V); wc_pop(r,WC_V);
        wc_push(r,WC_V);
        return !r->bad;
    }
    if (op<=11 || (op>=84 && op<=93)) {
        u32 align=op==0||op==11?4:op<=6?3:op<11?op-7:op<92?(op-84)%4:op-90;
        if (!r->memory || wc_u(r)>align) return 0;
        i->x=wc_u(r);
        if (op>=84 && op<=91) {
            i->base=wc_byte(r);
            if (i->base>=(16u>>align)) return 0;
            wc_pop(r,WC_V);
        } else if (op==11) wc_pop(r,WC_V);
        wc_pop(r,WC_I);
        if (op!=11 && (op<88 || op>91)) wc_push(r,WC_V);
    } else if (op==12 || op==13) {
        if (m->cap-m->len<2 || r->end-r->p<16) return 0;
        if (op==13) {
            for (int j=0;j<16;j++) if (r->p[j]>=32) return 0;
            wc_pop(r,WC_V); wc_pop(r,WC_V);
        }
        memcpy(m->code+m->len,r->p,16);
        r->p+=16; m->len+=2;
        wc_push(r,WC_V);
    } else if (op>=15 && op<=20) {
        wc_pop(r,wc_lane_type[op-15]); wc_push(r,WC_V);
    } else if (op>=21 && op<=34) {
        int lane=op<24?0:op<27?1:2+(op-27)/2;
        int set=op==23 || op==26 || (op>=28 && !(op&1));
        i->base=wc_lane_width[lane];
        i->x=wc_byte(r);
        if (i->x>=16u/i->base) return 0;
        if (set) wc_pop(r,wc_lane_type[lane]);
        wc_pop(r,WC_V);
        wc_push(r,set?WC_V:wc_lane_type[lane]);
    } else if (op==14 || (op>=35 && op<=64) || (op>=94 && op<=223)) {
        int kind=wc_lane_op(op);
        if (kind==WV_BAD) return 0;
        i->base=kind;
        if (kind==WV_SHIFT) wc_pop(r,WC_I);
        if (kind==WV_BINARY) wc_pop(r,WC_V);
        wc_pop(r,WC_V);
        wc_push(r,kind==WV_REDUCE?WC_I:WC_V);
    } else if (op==83) {
        wc_pop(r,WC_V); wc_push(r,WC_I);
    } else if (op==77 || op==224 || op==225 || op==227 || op==236 || op==237 ||
               op==239 || op>=248) {
        wc_pop(r,WC_V); wc_push(r,WC_V);
    } else if ((op>=65 && op<=76) || (op>=78 && op<=82) ||
               (op>=228 && op<=235) || (op>=240 && op<=247)) {
        if (op==82) wc_pop(r,WC_V);
        wc_pop(r,WC_V); wc_pop(r,WC_V);
        wc_push(r,WC_V);
    } else return 0;
    return !r->bad;
}

static int wc_body(wc_decoder *r, wc_fn *fn) {
    wc_mod *m=r->m;
    wc_sig *sig=&m->sig[fn->type];
    fn->pc=m->len; fn->locals=sig->n; fn->peak=0; fn->calls=0;
    memcpy(r->locals,sig->arg,sig->n);
    u32 groups=wc_u(r);
    if (groups>256) return 0;
    while (groups--) {
        u32 n=wc_u(r);
        u8 t=wc_byte(r);
        if (n>WC_LOCALS-(u32)fn->locals || (!wc_type(t) && !wc_ref_type(t))) return 0;
        memset(r->locals+fn->locals,t,n);
        fn->locals+=n;
    }
    r->depth=1; r->sp=0;
    r->labels[0]=(wc_block){.result=sig->ret};
    while (r->depth) {
        if (r->bad || m->len>=m->cap || r->p>=r->end) return 0;
        wc_block *b=&r->labels[r->depth-1];
        u8 op=wc_byte(r), t=0;
        wc_ins *i=&m->code[m->len++];
        i->op=op;
        if (op==0) wc_dead(r);
        else if (op==1) {}
        else if (op>=2 && op<=4) {
            if (op==4) wc_pop(r,WC_I);
            t=wc_byte(r);
            if (r->depth>=WC_LABELS || (t!=64 && !wc_type(t) && !wc_ref_type(t))) return 0;
            wc_block *child=&r->labels[r->depth++];
            *child=(wc_block){.kind=op,.result=t==64?0:t,.start=m->len,.base=r->sp};
        } else if (op==5 || op==11) {
            if (b->result) wc_pop(r,b->result);
            if (r->sp!=b->base) return 0;
            if (op==5) {
                if (b->kind!=4 || b->other) return 0;
                /* Only the false edge skips to else. Earlier branches to
                   the if label still have to jump over both arms. */
                m->code[b->start-1].x=m->len;
                b->other=1; b->dead=0;
                wc_target(m,b,i,0);
            } else {
                if (b->kind==4 && b->result && !b->other) return 0;
                if (b->kind==4 && !b->other) m->code[b->start-1].x=m->len;
                wc_patch(m,b);
                r->depth--;
                if (b->result) wc_push(r,b->result);
            }
        } else if (op>=12 && op<=15) {
            if (op==13 || op==14) wc_pop(r,WC_I);
            u32 n=op==14?wc_u(r):0;
            if (n>8192 || (op==14 && n+1>m->cap-m->len)) return 0;
            if (op==14) i->x=n;
            for (u32 j=0;j<=n;j++) {
                u32 depth=op==15?r->depth-1:wc_u(r);
                if (depth>=r->depth) return 0;
                wc_block *label=&r->labels[r->depth-depth-1];
                u8 ret=label->kind==3?0:label->result;
                if (j && t!=ret) return 0;
                t=ret;
                wc_target(m,label,op==14?&m->code[m->len++]:i,t!=0);
            }
            if (t) { wc_pop(r,t); if (op==13) wc_push(r,t); }
            if (op!=13) wc_dead(r);
        } else if (op>=16 && op<=19) {
            fn->calls=1;
            i->x=wc_u(r);
            if (op&1) {
                if (r->table!=1 || wc_u(r)!=0 || i->x>=m->types) return 0;
                wc_pop(r,WC_I);
            } else if (i->x>=m->count) return 0;
            wc_sig *s=&m->sig[(op&1)?i->x:m->fn[i->x].type];
            for (int k=s->n-1;k>=0;k--) wc_pop(r,s->arg[k]);
            if (op>=18) {
                if (s->ret!=sig->ret) return 0;
                wc_dead(r);
            } else if (s->ret) wc_push(r,s->ret);
        } else if (op==26) wc_pop(r,0);
        else if (op==27 || op==28) {
            /* Typed select carries exactly one result type. Its runtime
               stack operation is identical to the untyped instruction. */
            if (op==28 && (wc_u(r)!=1 || (!wc_type(t=wc_byte(r)) && !wc_ref_type(t)))) return 0;
            wc_pop(r,WC_I); t=wc_pop(r,t); t=wc_pop(r,t);
            if (op==27 && wc_ref_type(t)) return 0;
            wc_push(r,t);
            i->op=27;
        } else if (op>=32 && op<=34) {
            i->x=wc_u(r);
            if (i->x>=fn->locals) return 0;
            t=r->locals[i->x];
            if (op!=32) wc_pop(r,t);
            if (op!=33) wc_push(r,t);
        } else if (op==35 || op==36) {
            i->x=wc_u(r);
            if (i->x>=r->ng) return 0;
            t=r->globals[i->x];
            i->base=t&127;
            if (op==35) wc_push(r,i->base);
            else { if (!(t&128)) return 0; wc_pop(r,i->base); }
        } else if (op==37 || op==38) {
            if (!r->table || wc_u(r)) return 0;
            t=r->table==1 ? WC_FUNC : WC_EXTERN;
            if (op==38) wc_pop(r,t);
            wc_pop(r,WC_I);
            if (op==37) { wc_push(r,t); m->references=1; }
        } else if (op>=40 && op<=62) {
            if (!r->memory || wc_u(r)>wc_align[op-40]) return 0;
            i->x=wc_u(r);
            t=op==42||op==56?WC_F:op==43||op==57?WC_D:
              op==41||op==55||(op>=48&&op<=53)||op>=60?WC_L:WC_I;
            if (op>=54) wc_pop(r,t);
            wc_pop(r,WC_I);
            if (op<54) wc_push(r,t);
        } else if (op==63 || op==64) {
            if (!r->memory || wc_byte(r)!=0) return 0;
            if (op==64) wc_pop(r,WC_I);
            wc_push(r,WC_I);
        } else if (op>=65 && op<=68) {
            wc_push(r,192-op);
            if (op==65) i->x=(u32)wc_leb(r,32,1);
            else if (op==66) {
                if (m->len>=m->cap) return 0;
                u64 v=wc_leb(r,64,1);
                memcpy(&m->code[m->len++],&v,8);
            } else {
                int n=op==67?4:8;
                if (r->end-r->p<n || (n==8 && m->len>=m->cap)) return 0;
                if (n==4) memcpy(&i->x,r->p,4);
                else memcpy(&m->code[m->len++],r->p,8);
                r->p+=n;
            }
        } else if (op>=69 && op<=166) {
            t=op<80?WC_I:op<91?WC_L:op<97?WC_F:op<103?WC_D:
              op<121?WC_I:op<139?WC_L:op<153?WC_F:WC_D;
            wc_pop(r,t);
            if ((op<=102 && op!=69 && op!=80) || (op>=106 && op<=120) ||
                (op>=124 && op<=138) || (op>=139 && (op-139)%14>=7)) wc_pop(r,t);
            wc_push(r,op<103?WC_I:t);
        } else if (op>=167 && op<=196) {
            wc_pop(r,op<192?wc_in[op-167]:op<=193?WC_I:WC_L);
            wc_push(r,op<=171||op==188||op==192||op==193?WC_I:
                       op<=177||op==189||op>=194?WC_L:op<=182||op==190?WC_F:WC_D);
        } else if (op==208) {
            t=wc_byte(r);
            if (!wc_ref_type(t)) return 0;
            wc_push(r,t);
        } else if (op==209) {
            t=wc_pop(r,0);
            if (t && !wc_ref_type(t)) return 0;
            wc_push(r,WC_I);
        } else if (op==210) {
            i->x=wc_u(r);
            if (i->x>=m->count || !r->declared[i->x]) return 0;
            m->references=1;
            wc_push(r,WC_FUNC);
        } else if (op==252) {
            u32 mode=wc_u(r);
            if (mode>17) return 0;
            i->base=mode;
            if (mode<8) {
                wc_pop(r,mode&2?WC_D:WC_F); wc_push(r,mode<4?WC_I:WC_L);
            } else if (mode>=12) {
                /* table.init and elem.drop name an element segment.
                   Index zero is the only supported table. */
                if (mode==12 || mode==13) {
                    i->x=wc_u(r);
                    if (i->x>=r->elements) return 0;
                    if (mode==12 && r->element_types[i->x]!=(r->table==1 ? WC_FUNC : WC_EXTERN))
                        return 0;
                }
                if (mode!=13) {
                    if (!r->table || wc_u(r)!=0 || (mode==14 && wc_u(r)!=0)) return 0;
                    if (mode==15 || mode==17) {
                        wc_pop(r,WC_I);
                        wc_pop(r,r->table==1 ? WC_FUNC : WC_EXTERN);
                        if (mode==17) wc_pop(r,WC_I);
                        else wc_push(r,WC_I);
                    } else if (mode==16) wc_push(r,WC_I);
                    else { wc_pop(r,WC_I); wc_pop(r,WC_I); wc_pop(r,WC_I); }
                }
            } else {
                if (mode<=9) {
                    i->x=wc_u(r);
                    if (r->data<0 || i->x>=(u32)r->data) return 0;
                }
                if (mode!=9) {
                    if (!r->memory || wc_byte(r) || (mode==10 && wc_byte(r))) return 0;
                    wc_pop(r,WC_I); wc_pop(r,WC_I); wc_pop(r,WC_I);
                }
            }
        } else if (op==253) {
            if (!wc_simd(r,i)) return 0;
        } else return 0;
        if (r->sp>fn->peak) fn->peak=r->sp;
    }
    fn->end=m->len;
    return !r->bad && r->p==r->end;
}

/* The signature records and function type indices arrive as bounded,
   fixed-width buffers. Copy them before any call back to the page. */
static jval wc_decode(jctx *J, jval self, jval *a, int n) {
    (void)self;
    const u8 *code,*types,*ids,*gl;
    u32 bytes,nt,nf,ng;
    const u8 *declared,*element_types;
    u32 supplied,elements;
    if (n!=10 || !tx_bytes_of(a[9],&declared,&supplied) || !tx_bytes_of(a[0],&code,&bytes) || bytes>2097152 ||
        !tx_bytes_of(a[1],&types,&nt) || nt%sizeof(wc_sig) || nt>1024*sizeof(wc_sig) ||
        !tx_bytes_of(a[2],&ids,&nf) || nf%2 || nf>16384*2 ||
        !tx_bytes_of(a[3],&gl,&ng) || ng>1024) return js_undef();
    if (!tx_bytes_of(a[8],&element_types,&elements) || elements>1024) return js_undef();
    for (int j=4;j<8;j++) if (a[j].t!=JS_NUM) return js_undef();
    u32 imports=js_d_to_i32(a[4].num);
    if (imports>nf/2 || supplied!=nf/2) return js_undef();
    jobj *obj=js_object(J,JO_WASM);
    if (!obj) return js_undef();
    wc_mod *m=js_alloc(J,sizeof(*m));
    if (!m) return js_undef();
    obj->internal=m;
    m->references=0;
    m->imports=imports; m->types=nt/sizeof(wc_sig); m->count=nf/2;
    m->cap=bytes>WC_LIMIT?WC_LIMIT:bytes;
    m->sig=js_alloc(J,nt);
    m->fn=js_alloc(J,m->count*sizeof(wc_fn));
    m->code=js_alloc(J,m->cap*sizeof(wc_ins));
    if (!m->sig || !m->fn || !m->code || J->sig!=JS_OK) return js_undef();
    memcpy(m->sig,types,nt);
    for (u32 j=0;j<m->types;j++) {
        wc_sig *s=m->sig+j;
        if (s->n>WC_PARAMS) return js_undef();
        /* A reference can now enter through a parameter or import result,
           even when this module never reads a table. */
        for (int k=-1;k<s->n;k++) {
            u8 t=k<0?s->ret:s->arg[k];
            if (wc_ref_type(t)) m->references=1;
            else if (!wc_type(t) && (k>=0 || t)) return js_undef();
        }
    }
    for (u32 j=0;j<m->count;j++) {
        u32 type=ids[j*2]|(ids[j*2+1]<<8);
        if (type>=m->types) return js_undef();
        m->fn[j].type=type;
    }
    wc_decoder *r=malloc(sizeof(*r));
    if (!r) return js_undef();
    memset(r,0,sizeof(*r));
    r->m=m; r->p=code; r->end=code+bytes;
    r->memory=a[5].num==1; r->table=a[6].num==1?1:a[6].num==2?2:0;
    r->declared=declared;
    r->elements=elements;
    r->element_types=element_types;
    r->data=js_d_to_i32(a[7].num); r->ng=ng;
    memcpy(r->globals,gl,ng);
    int ok=1;
    for (u32 j=0;j<ng;j++) {
        u8 type=gl[j]&127;
        if (wc_ref_type(type)) m->references=1;
        else if (!wc_type(type)) ok=0;
    }
    for (u32 j=imports;ok && j<m->count;j++) {
        u32 size=wc_u(r);
        if (r->bad || size>(u32)(r->end-r->p) || !js_tick(J)) { ok=0; break; }
        r->end=r->p+size;
        ok=wc_body(r,&m->fn[j]);
        r->end=code+bytes;
    }
    ok=ok && r->p==r->end;
    free(r);
    return ok?js_from_obj(obj):js_undef();
}

static double wc_float(u32 op, double a, double b) {
    if (op>=2 && op<=5 && (a==0 || a!=a)) return a;
    switch (op) {
    case 0: return js_fabs(a);
    case 1: return -a;
    case 2: return -js_floor(-a);
    case 3: return js_floor(a);
    case 4: return a<0 && a>-1?-0.0:js_trunc(a);
    case 5: {
        double lo=js_floor(a), d=a-lo;
        if (d<0.5 || (d==0.5 && lo*0.5==js_trunc(lo*0.5))) return lo;
        return -js_floor(-a);
    }
    case 6: return js_sqrt(a);
    case 7: return a+b;
    case 8: return a-b;
    case 9: return a*b;
    case 10: return a/b;
    case 11: case 12:
        if (a!=a || b!=b) return a+b;
        if (a==b) return ((wc_value){.d=a}.q>>63)==(op==11)?a:b;
        return (a<b)==(op==11)?a:b;
    default: {
        wc_value x={.d=a}, y={.d=b};
        x.q=(x.q&~(1ull<<63))|(y.q&(1ull<<63));
        return x.d;
    }
    }
}
static int wc_compare(int op, double a, double b) {
    return op==0?a==b:op==1?a!=b:op==2?a<b:op==3?a>b:op==4?a<=b:a>=b;
}
static int wc_convert(wc_value *x, int kind, int saturate) {
    double d=kind&2?x->d:(double)x->f;
    if (d==d) d=js_trunc(d);
    int wide=kind&4, uns=kind&1;
    double bound=wide?0x1p63:0x1p31;
    if (uns) bound*=2;
    if (!(d>=(uns?0:-bound) && d<bound)) {
        if (!saturate) return 0;
        u64 high=wide?1ull<<63:1ull<<31;
        x->q=d!=d?0:d<0?(uns?0:high):(uns?high*2-1:high-1);
    } else x->q=uns?(u64)d:(u64)(i64)d;
    return 1;
}
static const char *wc_numeric(int op, wc_value *v, u32 *sp) {
    int binary=(op<=102 && op!=69 && op!=80) || (op>=106 && op<=120) ||
               (op>=124 && op<=138) || (op>=139 && op<=166 && (op-139)%14>=7);
    wc_value b=v[*sp-1];
    *sp-=binary;
    wc_value *p=v+*sp-1, a=*p;
    if (op==69 || op==80) p->i=op==69?!a.i:!a.q;
    else if (op<91) {
        int k=op<80?op-70:op-81;
        i64 x=op<80?a.s:a.l, y=op<80?b.s:b.l;
        u64 u=op<80?a.i:a.q, w=op<80?b.i:b.q;
        p->i=k==0?x==y:k==1?x!=y:k==2?x<y:k==3?u<w:k==4?x>y:
             k==5?u>w:k==6?x<=y:k==7?u<=w:k==8?x>=y:u>=w;
    } else if (op<=102) p->i=op<97?wc_compare(op-91,a.f,b.f):wc_compare(op-97,a.d,b.d);
    else if (op<=138) {
        int wide=op>=121, k=op-(wide?121:103);
        u64 x=wide?a.q:a.i, y=wide?b.q:b.i;
        i64 s=wide?a.l:a.s, t=wide?b.l:b.s;
        int mask=wide?63:31, shift=y&mask;
        if (k>=6 && k<=9 && !y) return "Division by zero";
        if ((k==6 || k==8) && x==(1ull<<mask) && t==-1) {
            if (k==6) return "Integer overflow";
            p->q=0;
            return 0;
        }
        switch (k) {
        case 0: p->q=x?__builtin_clzll(x)-(wide?0:32):mask+1; break;
        case 1: p->q=x?__builtin_ctzll(x):mask+1; break;
        case 2: p->q=__builtin_popcountll(x); break;
        case 3: p->q=x+y; break;
        case 4: p->q=x-y; break;
        case 5: p->q=x*y; break;
        case 6: p->l=s/t; break;
        case 7: p->q=x/y; break;
        case 8: p->l=s%t; break;
        case 9: p->q=x%y; break;
        case 10: p->q=x&y; break;
        case 11: p->q=x|y; break;
        case 12: p->q=x^y; break;
        case 13: p->q=x<<shift; break;
        case 14: p->l=s>>shift; break;
        case 15: p->q=x>>shift; break;
        case 16: p->q=(x<<shift)|(x>>(-shift&mask)); break;
        case 17: p->q=(x>>shift)|(x<<(-shift&mask)); break;
        }
    } else if (op<153) p->f=(float)wc_float(op-139,a.f,b.f);
    else if (op<=166) p->d=wc_float(op-153,a.d,b.d);
    else if ((op>=168 && op<=171) || (op>=174 && op<=177)) {
        if (!wc_convert(p,op-(op<174?168:170),0)) return "Invalid conversion";
    } else switch (op) {
    case 172: case 196: p->l=a.s; break;
    case 173: p->q=a.i; break;
    case 178: p->f=(float)a.s; break;
    case 179: p->f=(float)a.i; break;
    case 180: p->f=(float)a.l; break;
    case 181: p->f=(float)a.q; break;
    case 182: p->f=(float)a.d; break;
    case 183: p->d=(double)a.s; break;
    case 184: p->d=(double)a.i; break;
    case 185: p->d=(double)a.l; break;
    case 186: p->d=(double)a.q; break;
    case 187: p->d=a.f; break;
    case 192: case 194: p->l=(signed char)a.i; break;
    case 193: case 195: p->l=(short)a.i; break;
    /* Wrap and reinterpret already have the correct low bits. */
    }
    return 0;
}

static void wc_splat(wc_value *p, int width) {
    for (int j=width;j<16;j++) p->bytes[j]=p->bytes[j%width];
}
static inline u64 wc_lane(const wc_value *v, int w, int j) {
    return w==1?v->bytes[j]:w==2?v->halves[j]:w==4?v->words[j]:v->longs[j];
}
static inline void wc_put_lane(wc_value *v, int w, int j, u64 x) {
    if (w==1) v->bytes[j]=(u8)x;
    else if (w==2) v->halves[j]=(u16)x;
    else if (w==4) v->words[j]=(u32)x;
    else v->longs[j]=x;
}
static inline i64 wc_signed(u64 value, int w) {
    return w==1?(signed char)value:w==2?(short)value:w==4?(int)value:(i64)value;
}
static inline i64 wc_sat(i64 x, int w, int uns) {
    i64 lo=uns?0:-(1ll<<(8*w-1)), hi=(1ll<<(8*w-!uns))-1;
    return x<lo?lo:x>hi?hi:x;
}
static inline i64 wc_extend(const wc_value *v, int w, int i, int uns) {
    u64 x=wc_lane(v,w,i);
    return uns?(i64)x:wc_signed(x,w);
}

/* Inputs have been copied off the stack, so a widening operation can
   overwrite the result slot without consuming its own output. */
static void wc_lanes(int op, wc_value *p, const wc_value *a, const wc_value *b) {
    if (op==14) {
        for (int j=0;j<16;j++) p->bytes[j]=b->bytes[j]<16?a->bytes[b->bytes[j]]:0;
        return;
    }
    if (op<65 || (op>=214 && op<=219)) {
        int wide=op>=214, w=wide?8:1<<((op-35)/10), k=wide?op-214:(op-35)%10;
        if (wide && k>=2) k=k*2-2;
        for (int j=0;j<16/w;j++) {
            u64 x=wc_lane(a,w,j), y=wc_lane(b,w,j);
            i64 sx=wc_signed(x,w), sy=wc_signed(y,w);
            int yes=k==0?x==y:k==1?x!=y:k==2?sx<sy:k==3?x<y:k==4?sx>sy:
                    k==5?x>y:k==6?sx<=sy:k==7?x<=y:k==8?sx>=sy:x>=y;
            wc_put_lane(p,w,j,0ull-yes);
        }
        return;
    }
    if (op==94 || op==95) {
        if (op==94) { p->longs[1]=0; for(int j=0;j<2;j++) p->floats[j]=(float)a->doubles[j]; }
        else for (int j=0;j<2;j++) p->doubles[j]=a->floats[j];
        return;
    }
    if ((op>=103 && op<=106) || op==116 || op==117 || op==122 || op==148) {
        if (op<=106) for (int j=0;j<4;j++) p->floats[j]=(float)wc_float(op-101,a->floats[j],0);
        else for (int j=0;j<2;j++) p->doubles[j]=wc_float(op==116?2:op==117?3:op==122?4:5,a->doubles[j],0);
        return;
    }
    if (op>=124 && op<=127) {
        int half=op<126?1:2;
        for (int j=0;j<8/half;j++) wc_put_lane(p,2*half,j,
            wc_extend(a,half,2*j,op&1)+wc_extend(a,half,2*j+1,op&1));
        return;
    }
    if (op==186) {
        for (int j=0;j<4;j++) {
            int i=j*2;
            p->words[j]=(u32)((i64)(short)a->halves[i]*(short)b->halves[i] +
                              (i64)(short)a->halves[i+1]*(short)b->halves[i+1]);
        }
        return;
    }
    int k=op&31, w=1<<((op-96)/32), n=16/w;
    int shift=b->i&(8*w-1);
    u32 mask=0;
    for (int j=0;j<n;j++) {
        u64 x=wc_lane(a,w,j), y=wc_lane(b,w,j), result;
        i64 sx=wc_signed(x,w), sy=wc_signed(y,w);
        switch (k) {
        case 0: result=sx<0?0-x:x; break;
        case 1: result=0-x; break;
        case 2: result=w==1?__builtin_popcount((u32)x):wc_sat((sx*sy+16384)>>15,w,0); break;
        case 3: case 4: mask|=(u32)(k==3?x!=0:sx<0)<<j; continue;
        case 5: case 6:
            result=wc_sat(wc_signed(wc_lane(j<n/2?a:b,w*2,j%(n/2)),w*2),w,k==6);
            break;
        case 7: case 8: case 9: case 10:
            result=wc_extend(a,w/2,j+((k-7)&1)*n,k>=9); break;
        case 11: result=x<<shift; break;
        case 12: result=(u64)(sx>>shift); break;
        case 13: result=x>>shift; break;
        case 14: result=x+y; break;
        case 15: result=wc_sat(sx+sy,w,0); break;
        case 16: result=wc_sat((i64)x+(i64)y,w,1); break;
        case 17: result=x-y; break;
        case 18: result=wc_sat(sx-sy,w,0); break;
        case 19: result=wc_sat((i64)x-(i64)y,w,1); break;
        case 21: result=x*y; break;
        case 22: result=sx<sy?x:y; break;
        case 23: result=x<y?x:y; break;
        case 24: result=sx>sy?x:y; break;
        case 25: result=x>y?x:y; break;
        case 27: result=(x+y+1)>>1; break;
        default: {
            int index=j+(k&1)*n;
            result=(u64)wc_extend(a,w/2,index,k>=30)*(u64)wc_extend(b,w/2,index,k>=30);
            break;
        }
        }
        wc_put_lane(p,w,j,result);
    }
    if (k==3 || k==4) p->i=k==3?mask==(1u<<n)-1:mask;
}

static void wc_vector(wc_ins *ins, wc_value *v, u32 *sp, wc_ins **pc) {
    int op=ins->op-256;
    if (op==12) {
        memcpy(&v[(*sp)++],*pc,16);
        *pc+=2;
        return;
    }
    if (op>=0x105) {
        wc_value add={0};
        if (op!=0x112) add=v[--*sp];
        wc_value rhs=v[--*sp];
        wc_value *dst=&v[*sp-1];
        if (op<=0x108) {
            /* Use two roundings on every CPU. The negative variant
               negates the product before adding the third operand. */
            int neg=op==0x106 || op==0x108;
            if (op<=0x106) {
                for (int j=0;j<4;j++) {
                    float product=dst->floats[j]*rhs.floats[j];
                    dst->floats[j]=(neg?-product:product)+add.floats[j];
                }
            } else {
                for (int j=0;j<2;j++) {
                    double product=dst->doubles[j]*rhs.doubles[j];
                    dst->doubles[j]=(neg?-product:product)+add.doubles[j];
                }
            }
        } else {
            /* Treat both bytes as signed and wrap the intermediate
               pairs to 16 bits. Accumulation wraps modulo 2^32. */
            for (int j=0;j<8;j++) {
                int i=2*j;
                int pair=(signed char)dst->bytes[i]*(signed char)rhs.bytes[i]
                        +(signed char)dst->bytes[i+1]*(signed char)rhs.bytes[i+1];
                dst->halves[j]=(u16)pair;
            }
            if (op==0x113) for (int j=0;j<4;j++) {
                int sum=(short)dst->halves[2*j]+(short)dst->halves[2*j+1];
                dst->words[j]=add.words[j]+(u32)sum;
            }
        }
        return;
    }
    wc_value b=v[*sp-1], c={0};
    if (op==14 || (op>=35 && op<=64) || (op>=94 && op<=223)) {
        if (ins->base==WV_BINARY || ins->base==WV_SHIFT) --*sp;
        wc_value *out=v+*sp-1, lhs=*out;
        wc_lanes(op,out,&lhs,&b);
        return;
    }
    if (op==82) { c=b; b=v[--*sp-1]; }
    int set=op==23 || op==26 || (op>=28 && op<=34 && !(op&1));
    if (op==13 || set || (op>=65 && op<=82 && op!=77) ||
        (op>=228 && op<=235) || (op>=240 && op<=247)) --*sp;
    wc_value *p=v+*sp-1, a=*p;
    if (op==13) {
        u8 *indices=(u8 *)*pc;
        for (int j=0;j<16;j++) {
            u8 k=indices[j];
            p->bytes[j]=k<16?a.bytes[k]:b.bytes[k-16];
        }
        *pc+=2;
    } else if (op<=20) wc_splat(p,wc_lane_width[op-15]);
    else if (op<=34) {
        int off=ins->base*ins->x;
        if (set) memcpy(p->bytes+off,&b,ins->base);
        else {
            p->q=0;
            memcpy(p,a.bytes+off,ins->base);
            if (op==21) p->s=(signed char)p->i;
            if (op==24) p->s=(short)p->i;
        }
    } else if (op<=76) {
        if (op<71) for (int j=0;j<4;j++) p->words[j]=-wc_compare(op-65,a.floats[j],b.floats[j]);
        else for (int j=0;j<2;j++) p->longs[j]=0ull-wc_compare(op-71,a.doubles[j],b.doubles[j]);
    } else if (op<=82) {
        for (int j=0;j<2;j++) {
            u64 x=a.longs[j], y=b.longs[j], z=c.longs[j];
            p->longs[j]=op==77?~x:op==78?x&y:op==79?x&~y:op==80?x|y:op==81?x^y:(x&z)|(y&~z);
        }
    } else if (op==83) p->i=!!(a.q|a.longs[1]);
    else if (op>=252) {
        p->longs[1]=0;
        for (int j=0;j<2;j++) {
            wc_value t={.d=a.doubles[j]};
            if (op<=253) { wc_convert(&t,2+(op&1),1); p->words[j]=t.i; }
            else p->doubles[j]=op==254?(double)(int)a.words[j]:(double)a.words[j];
        }
    } else if (op>=248) {
        for (int j=0;j<4;j++) {
            wc_value t={.i=a.words[j]};
            if (op<=249) { wc_convert(&t,op&1,1); p->words[j]=t.i; }
            else p->floats[j]=op==250?(float)t.s:(float)t.i;
        }
    } else {
        int wide=op>=236, k=op-(wide?236:224);
        k=k==3?6:k>=4?k+3:k;
        for (int j=0;j<(wide?2:4);j++) {
            double x=wide?a.doubles[j]:a.floats[j], y=wide?b.doubles[j]:b.floats[j];
            double z=k==13?(y<x?y:x):k==14?(x<y?y:x):wc_float(k,x,y);
            if (wide) p->doubles[j]=z;
            else p->floats[j]=(float)z;
        }
    }
}

/* Locals are zero-initialised. Interchange the two nullish tags at
   the JS boundary so a zero slot means ref.null while an externref
   containing JavaScript undefined stays distinct. */
static jval wc_ref_swap(jval value) {
    if (value.t==JS_NULL) return js_undef();
    if (value.t==JS_UNDEF) return js_null();
    return value;
}

static jval wc_to_js(jctx *J, wc_value x, u8 type) {
    if (wc_ref_type(type)) return wc_ref_swap(x.ref);
    if (type==WC_L) {
        jbint *b=jsb_from_u64(J,x.l<0?0-x.q:x.q,x.l<0);
        return b?js_from_big(b):js_undef();
    }
    return type==WC_I?js_num(x.s):type==WC_F?js_num(x.f):type==WC_D?js_num(x.d):js_undef();
}

/* Decode a run of numeric globals without invoking the JS byte reader
   for every field. A null result asks the general expression parser to
   start at the original offset. Only return a list for a complete section. */
static jval wc_globals(jctx *J,jval self,jval *a,int n) {
    (void)self;
    const u8 *src;
    u32 size;
    if (n!=2 || !tx_bytes_of(a[0],&src,&size) || size>2097152 || a[1].t!=JS_NUM ||
        !(a[1].num>=0 && a[1].num<=1024) || a[1].num!=(u32)a[1].num) return js_undef();
    u32 count=(u32)a[1].num;
    if (size<count*5 || !js_charge(J,8*count)) return js_undef();
    /* Stage only bits and types until the entire section matches.
       A final extended expression must not leave a second set of JS
       objects for the general parser to allocate again. */
    struct constants { wc_decoder reader; u64 bits[]; };
    struct constants *block=malloc(sizeof(*block)+count*sizeof(u64));
    if (!block) { js_out_of_memory(J); return js_undef(); }
    wc_decoder *r=&block->reader;
    r->p=src; r->end=src+size; r->bad=0;
    jval result=js_undef();
    for (u32 i=0;i<count;i++) {
        u8 type=wc_byte(r);
        u8 mut=wc_byte(r);
        u8 opcode=wc_byte(r);
        if (r->bad || mut>1) goto done;
        if (type<WC_D || type>WC_I || opcode!=192-type) { result=js_null(); goto done; }
        wc_value x={0};
        if (type==WC_I || type==WC_L) x.q=wc_leb(r,type==WC_I?32:64,1);
        else {
            u32 bytes=type==WC_D?8:4;
            if ((u32)(r->end-r->p)<bytes) goto done;
            memcpy(x.bytes,r->p,bytes);
            r->p+=bytes;
        }
        u8 end=wc_byte(r);
        if (r->bad) goto done;
        if (end!=11) { result=js_null(); goto done; }
        r->globals[i]=type | (mut<<7);
        block->bits[i]=x.q;
    }
    if (r->p!=r->end) goto done;
    jobj *list=js_array(J);
    if (!list) goto done;
    for (u32 i=0;i<count;i++) {
        u8 type=r->globals[i]&127, mut=r->globals[i]>>7;
        wc_value x={.q=block->bits[i]};
        jobj *spec=js_object_with(J,JO_PLAIN,0);
        if (!spec) break;
        js_set(J,spec,"type",js_num(type));
        js_set(J,spec,"mutable",js_num(mut));
        js_set(J,spec,"value",wc_to_js(J,x,type));
        if (J->sig!=JS_OK) break;
        js_arr_push(J,list,js_from_obj(spec));
        if (J->sig!=JS_OK) break;
    }
    if (list->len==count && J->sig==JS_OK) result=js_from_obj(list);
done:
    free(block);
    return result;
}

static int wc_from_js(jval v, wc_value *x, u8 type) {
    if (wc_ref_type(type)) {
        if (type==WC_FUNC && v.t!=JS_NULL && !js_callable(v)) return 0;
        x->ref=wc_ref_swap(v);
        return 1;
    }
    if (type==WC_L) {
        if (v.t!=JS_BIG || !v.big) return 0;
        jbint *b=v.big;
        u64 q=b->n?b->d[0]:0;
        if (b->n>=2) q|=(u64)b->d[1]<<32;
        x->q=b->neg?0-q:q;
        return 1;
    }
    if (v.t!=JS_NUM) return 0;
    if (type==WC_I) x->s=js_d_to_i32(v.num);
    else if (type==WC_F) x->f=(float)v.num;
    else if (type==WC_D) x->d=v.num;
    else return 0;
    return 1;
}

/* Calls share argument slots with their caller. A callback can collect
   garbage and grow memory. Keep references visible to the collector and
   refresh the linear memory buffer when the callback returns. */
typedef struct { wc_ins *pc; wc_fn *fn; u32 base, sp; } wc_frame;
typedef struct {
    wc_frame frames[WC_DEPTH];
    wc_value slots[WC_STACK];
} wc_workspace;

/* Cover the largest live activation so far. A small reference function
   should not clear and scan all 16,384 slots on every JS call. The decoder
   bounds each function's peak. Nested calls check the combined size. */
static void wc_cover(jwasm_roots *roots, wc_value *end) {
    const wc_value *prev=roots->hi;
    if (end<=prev) return;
    memset((void *)prev,0,(end-prev)*sizeof(*end));
    roots->hi=end;
}

static int wc_memory(jval buffer, u8 **data, u32 *size) {
    if (buffer.t==JS_UNDEF) { *data=0; *size=0; return 1; }
    if (!js_is_obj(buffer) || buffer.obj->kind!=JO_BUFFER) return 0;
    *data=ta_bytes(buffer.obj); *size=ta_buflen(buffer.obj);
    return *data && (*size&65535)==0;
}
static int wc_equal_sig(wc_sig *a, wc_sig *b) {
    if (a->ret!=b->ret || a->n!=b->n) return 0;
    for (int j=0;j<a->n;j++) if (a->arg[j]!=b->arg[j]) return 0;
    return 1;
}

static const char *wc_eval(jctx *J, wc_frame *frames, wc_value *v, wc_mod *m, u32 id,
                           jval hook, jval buffer, u8 *fast, const u8 *targets,
                           u32 target_count, jval *result) {
    u8 *mem;
    u32 bytes,base=0,depth=0,sp=0;
    wc_fn *fn=&m->fn[id];
    wc_ins *pc=m->code+fn->pc;
    jval args[WC_PARAMS+3];
    if (!wc_memory(buffer,&mem,&bytes)) return "Invalid linear memory";
    u32 params=m->sig[fn->type].n;
    memset(v+params,0,(fn->locals-params)*sizeof(*v));
    sp=fn->locals;
    const char *bounds="Memory access out of bounds";
    for (;;) {
        if (!J->wasm_fuel) return "Instruction limit";
        J->wasm_fuel--;
        if (!js_tick(J)) return 0;
        if (pc==m->code+fn->end) {
            int ret=m->sig[fn->type].ret;
            if (sp!=base+fn->locals+(ret!=0)) return "Invalid return";
            if (!depth) {
                if (ret) *result=wc_to_js(J,v[sp-1],ret);
                return 0;
            }
            if (ret) v[base]=v[sp-1];
            wc_frame frame=frames[--depth];
            pc=frame.pc; fn=frame.fn; base=frame.base; sp=frame.sp;
            continue;
        }
        wc_ins *i=pc++;
        u32 op=i->op, x=i->x;
        if (!op) return "Unreachable instruction";
        if (op<=3 || op==11) continue;
        if (op==4) { if (!v[--sp].i) pc=m->code+x; continue; }
        if (op==5) { pc=m->code+x; continue; }
        if (op<=15) {
            if (op==13 && !v[--sp].i) continue;
            if (op==14) { u32 ix=v[--sp].i; i=pc+(ix<x?ix:x); }
            u32 dest=base+fn->locals+(i->base&0x7fff);
            if (i->base&0x8000) { v[dest]=v[sp-1]; dest++; }
            sp=dest; pc=m->code+i->x;
            continue;
        }
        if (op>=16 && op<=19) {
            if (!frames) return "Invalid leaf call";
            int external=0, tail=op>=18;
            u32 index=0;
            wc_sig *s=&m->sig[(op&1)?x:m->fn[x].type];
            if (op&1) {
                index=v[--sp].i;
                u16 cached=0;
                if (index<target_count) memcpy(&cached,targets+index*2,2);
                if (cached) x=cached-1;
                else {
                    jval lookup[]={js_num(-1),js_num(index)};
                    jval target=js_call(J,hook,js_undef(),lookup,2);
                    if (J->sig!=JS_OK) return 0;
                    if (target.t!=JS_NUM) return "Uninitialised table entry";
                    external=target.num==-1;
                    if (!external) x=(u32)js_d_to_i32(target.num);
                }
                if (!external) {
                    if (x>=m->count || !wc_equal_sig(s,&m->sig[m->fn[x].type])) return "Call type mismatch";
                }
            }
            sp-=s->n;
            if (!external && x>=m->imports) {
                wc_fn *next=m->fn+x;
                if (tail) {
                    /* Discard this activation. Forward copies work even
                       when the callee takes more arguments than we did. */
                    for (int j=0;j<s->n;j++) v[base+j]=v[sp+j];
                    sp=base;
                } else {
                    if (depth>=WC_DEPTH) return "Call depth limit";
                    frames[depth++]=(wc_frame){pc,fn,base,sp+(s->ret!=0)};
                }
                if (sp+next->locals+next->peak>WC_STACK) return "Call depth limit";
                base=sp; fn=next; pc=m->code+fn->pc;
                if (m->references) wc_cover(J->wasm_roots,v+sp+fn->locals+fn->peak);
                memset(v+sp+s->n,0,(fn->locals-s->n)*sizeof(*v));
                sp+=fn->locals;
                continue;
            }
            int n=0;
            if (external) { args[n++]=js_num(-8); args[n++]=js_num(index); }
            args[n++]=js_num(x);
            for (int j=0;j<s->n;j++) {
                if (s->arg[j]==WC_V) return "Vector argument at JavaScript boundary";
                args[n++]=wc_to_js(J,v[sp+j],s->arg[j]);
            }
            if (J->sig!=JS_OK) return 0;
            jval answer=js_call(J,hook,js_undef(),args,n);
            if (J->sig!=JS_OK) return 0;
            if (tail) {
                sp=base+fn->locals;
                pc=m->code+fn->end;
            }
            if (s->ret && !wc_from_js(answer,&v[sp++],s->ret)) return "Invalid import result";
            if (mem) {
                args[0]=js_num(-5);
                buffer=js_call(J,hook,js_undef(),args,1);
                if (J->sig!=JS_OK) return 0;
                if (!wc_memory(buffer,&mem,&bytes)) return bounds;
            }
            continue;
        }
        if (op==26) { sp--; continue; }
        if (op==27) {
            if (!v[sp-1].i) v[sp-3]=v[sp-2];
            sp-=2;
            continue;
        }
        if (op==32) { v[sp++]=v[base+x]; continue; }
        if (op==33 || op==34) { v[base+x]=v[sp-1]; sp-=op==33; continue; }
        if (op==35 || op==36) {
            if (fast && x==0 && i->base==WC_I) {
                if (op==35) memcpy(&v[sp++],fast,4);
                else memcpy(fast,&v[--sp],4);
                continue;
            }
            args[0]=js_num(op==35?-2:-3); args[1]=js_num(x);
            if (op==36) args[2]=wc_to_js(J,v[--sp],i->base);
            if (J->sig!=JS_OK) return 0;
            jval res=js_call(J,hook,js_undef(),args,op==35?2:3);
            if (J->sig!=JS_OK) return 0;
            if (op==35 && !wc_from_js(res,&v[sp++],i->base)) return "Invalid global";
            continue;
        }
        if (op==208) { v[sp++].ref=js_undef(); continue; }
        if (op==209) { v[sp-1].i=v[sp-1].ref.t==JS_UNDEF; continue; }
        if (op==37 || op==38 || op==210) {
            args[0]=js_num(op==210?-12:op==38?-11:-10);
            if (op==38) args[2]=wc_ref_swap(v[--sp].ref);
            args[1]=js_num(op==210?x:v[--sp].i);
            jval val=js_call(J,hook,js_undef(),args,op==38?3:2);
            if (J->sig!=JS_OK) return 0;
            if (op!=38) v[sp++].ref=wc_ref_swap(val);
            continue;
        }
        if (op>=40 && op<=62) {
            u32 n=1u<<wc_align[op-40];
            int store=op>=54;
            sp-=store+1;
            u64 at=(u64)v[sp].i+x;
            if (at+n>bytes) return bounds;
            if (store) {
                if (n==4) memcpy(mem+at,&v[sp+1],4);
                else if (n==8) memcpy(mem+at,&v[sp+1],8);
                else if (n==2) memcpy(mem+at,&v[sp+1],2);
                else mem[at]=v[sp+1].bytes[0];
            } else {
                wc_value t={0};
                if (n==4) memcpy(&t,mem+at,4);
                else if (n==8) memcpy(&t,mem+at,8);
                else if (n==2) memcpy(&t,mem+at,2);
                else t.i=mem[at];
                if (op==44 || op==48) t.l=(signed char)t.i;
                if (op==46 || op==50) t.l=(short)t.i;
                if (op==52) t.l=t.s;
                v[sp++]=t;
            }
            continue;
        }
        if (op==63) { v[sp++].i=bytes>>16; continue; }
        if (op==64) {
            args[0]=js_num(-4); args[1]=js_num(v[sp-1].i);
            jval res=js_call(J,hook,js_undef(),args,2);
            if (J->sig!=JS_OK) return 0;
            if (!wc_from_js(res,&v[sp-1],WC_I)) return bounds;
            args[0]=js_num(-5);
            buffer=js_call(J,hook,js_undef(),args,1);
            if (J->sig!=JS_OK) return 0;
            if (!wc_memory(buffer,&mem,&bytes)) return bounds;
            continue;
        }
        if (op<=68) {
            if (op==65 || op==67) v[sp++].i=x;
            else { memcpy(&v[sp++],pc,8); pc++; }
            continue;
        }
        if (op==252) {
            u32 mode=i->base;
            if (mode<8) { wc_convert(&v[sp-1],mode,1); continue; }
            if (mode>=12) {
                args[0]=js_num(-9); args[1]=js_num(mode);
                args[2]=js_num(mode==12 || mode==13?x:0);
                int argc=3;
                if (mode==15 || mode==17) {
                    u32 count=v[--sp].i;
                    args[4]=wc_ref_swap(v[--sp].ref);
                    args[3]=js_num(mode==17?v[--sp].i:0);
                    args[5]=js_num(count);
                    argc=6;
                    u32 cost=count>16384?0:count>>4;
                    if (cost>J->wasm_fuel) return "Instruction limit";
                    J->wasm_fuel-=cost;
                } else if (mode==12 || mode==14) {
                    sp-=3;
                    for (int j=0;j<3;j++) args[argc++]=js_num(v[sp+j].i);
                    if (v[sp+2].i>16384) return "Table range out of bounds";
                    u32 cost=v[sp+2].i>>4;
                    if (cost>J->wasm_fuel) return "Instruction limit";
                    J->wasm_fuel-=cost;
                }
                jval result=js_call(J,hook,js_undef(),args,argc);
                if (J->sig!=JS_OK) return 0;
                if (mode==15 || mode==16) {
                    if (result.t!=JS_NUM) return "Missing table";
                    v[sp++].i=(u32)js_d_to_i32(result.num);
                }
                continue;
            }
            if (mode==9) {
                args[0]=js_num(-7); args[1]=js_num(x);
                js_call(J,hook,js_undef(),args,2);
                if (J->sig!=JS_OK) return 0;
                continue;
            }
            u32 len=v[--sp].i, src=v[--sp].i, dst=v[--sp].i, size=bytes;
            const u8 *from=mem;
            if ((u64)dst+len>bytes) return bounds;
            if (mode==8) {
                args[0]=js_num(-6); args[1]=js_num(x);
                jval part=js_call(J,hook,js_undef(),args,2);
                if (J->sig!=JS_OK) return 0;
                if (!tx_bytes_of(part,&from,&size)) size=0;
            }
            if (mode!=11 && (u64)src+len>size) return bounds;
            if ((len>>4)>J->wasm_fuel) return "Instruction limit";
            J->wasm_fuel-=len>>4;
            if (!len) continue;
            if (mode==11) memset(mem+dst,src&255,len);
            else if (mode==10 && src<dst && src+len>dst) {
                for (u32 j=len;j;j--) mem[dst+j-1]=mem[src+j-1];
            } else if (mode==10 && dst<src && dst+len>src) {
                for (u32 j=0;j<len;j++) mem[dst+j]=mem[src+j];
            } else if (mode!=10 || dst!=src) memcpy(mem+dst,from+src,len);
            continue;
        }
        if (op>=256) {
            u32 sub=op-256;
            if (sub<=11 || (sub>=84 && sub<=93)) {
                int lane=sub>=84 && sub<=91;
                u32 n=sub==0||sub==11?16:sub<=6?8:1u<<(sub<11?sub-7:lane?(sub-84)%4:sub-90);
                wc_value t={0};
                if (lane || sub==11) t=v[--sp];
                u64 at=(u64)v[--sp].i+x;
                if (at+n>bytes) return bounds;
                u8 *to=t.bytes+(lane?n*i->base:0);
                if (sub==11 || (sub>=88 && sub<=91)) memcpy(mem+at,to,n);
                else {
                    memcpy(to,mem+at,n);
                    if (sub>=1 && sub<=6) {
                        int w=1<<((sub-1)/2);
                        for (int j=8/w-1;j>=0;j--) wc_put_lane(&t,2*w,j,wc_extend(&t,w,j,!(sub&1)));
                    } else if (sub>=7 && sub<=10) wc_splat(&t,n);
                    v[sp++]=t;
                }
            } else wc_vector(i,v,&sp,&pc);
            continue;
        }
        const char *err=wc_numeric(op,v,&sp);
        if (err) return err;
    }
}

/* JS exceptions propagate untouched. A string from this private function
   is a trap, translated by the wrapper into a WebAssembly.RuntimeError. */
static jval wc_run(jctx *J, jval self, jval *a, int n) {
    (void)self;
    if (n<6 || !js_is_obj(a[0]) || a[0].obj->kind!=JO_WASM || a[1].t!=JS_NUM ||
        !js_callable(a[2])) return js_undef();
    wc_mod *m=a[0].obj->internal;
    u32 id=js_d_to_i32(a[1].num);
    if (!m || id>=m->count || id<m->imports) return js_undef();
    wc_sig *s=&m->sig[m->fn[id].type];
    if (n!=6+s->n || s->ret==WC_V || J->wasm_depth>=24)
        return js_from_str(js_str(J,"Invalid call or reentry limit"));
    /* Most calls from JS into a small module need just a few slots.
       The validator counted all locals, peak operands and call opcodes,
       including indirect and tail calls. A reentrant call gets its own
       storage. Keep reference values on the normal rooted path. */
    wc_value local[64];
    wc_fn *entry=&m->fn[id];
    wc_workspace *ws=0;
    wc_value *slots=local;
    if (m->references || entry->calls || (unsigned)(entry->locals+entry->peak)>sizeof(local)/sizeof(*local)) {
        ws=malloc(sizeof(*ws));
        if (!ws) return js_from_str(js_str(J,"WebAssembly stack allocation failed"));
        slots=ws->slots;
    }
    jwasm_roots roots={J->wasm_roots,slots,slots};
    if (m->references) {
        wc_cover(&roots,slots+entry->locals+entry->peak);
        J->wasm_roots=&roots;
    }
    const char *err=0;
    jval result=js_undef();
    for (int j=0;j<s->n;j++)
        if (!wc_from_js(a[j+6],&slots[j],s->arg[j])) err="Invalid argument";
    u8 *fast=0;
    if (js_is_obj(a[4]) && a[4].obj->kind==JO_TYPED && a[4].obj->internal) {
        jtyped *t=a[4].obj->internal;
        if (t->type==TA_I32 && t->len==1) fast=ta_bytes(t->buf)+t->off;
    }
    const u8 *targets=0;
    u32 target_count=0;
    if (tx_bytes_of(a[5],&targets,&target_count)) target_count/=2;
    /* Keep imported JS and reentrant Wasm on the same work budget.
       Large modules get up to 15 seconds of extra execution time in
       total per task, never a fresh deadline for each call. */
    int ordinary=J->time_cap, begin=0;
    /* A frame or worker must keep its shorter task deadline. */
    int extra=J==&jd_J && ordinary>0 && !J->wasm_depth && m->len>=65536 ? 1500-J->wasm_credit : 0;
    if (extra>0) { begin=ticks(); J->time_cap+=extra; }
    if (!J->wasm_depth++) J->wasm_fuel=m->len>=65536?64000000:4000000;
    if (!err) err=wc_eval(J,ws ? ws->frames : 0,slots,m,id,a[2],a[3],fast,targets,target_count,&result);
    if (extra>0) {
        int elapsed=ticks()-begin;
        if (elapsed>extra) elapsed=extra;
        if (elapsed>0) { J->run_since+=elapsed; J->wasm_credit+=elapsed; }
        J->time_cap=ordinary;
    }
    J->wasm_depth--;
    J->wasm_roots=roots.prev;
    if (ws) free(ws);
    if (err) return js_from_str(js_str(J,err));
    /* The private invoke API reports traps as strings. An externref can
       itself be a string or any other JS value, so wrap only these results
       and let the bridge extract the value without inspecting it. */
    if (s->ret==WC_EXTERN && J->sig==JS_OK) {
        jobj *wrapped=js_array(J);
        if (!wrapped || !js_arr_set(J,wrapped,0,result)) return js_undef();
        return js_from_obj(wrapped);
    }
    return result;
}
