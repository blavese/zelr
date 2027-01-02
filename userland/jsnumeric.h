#pragma once
/* Short counted loops over numbers and dense arrays. Resolve plain
   bindings once, keep the usual interpreter for anything observable
   (getters, proxies, sparse slots, conversions or a replaced built-in).
   No JS can run between resolving the names and using the plan. */

enum { JN_LITERAL, JN_LOCAL, JN_LOAD, JN_CODE, JN_STORE, JN_WRITE,
       JN_ADD, JN_SUB, JN_MUL, JN_REM, JN_DROP, JN_RESULT };
typedef struct {
    int op;
    union { double number; jval *slot; };
} jn_op;
typedef struct {
    jctx *J;
    jscope *sc;
    int count, cost, depth, writes;
    jn_op ops[80];
} jn_plan;

static jval *jn_variable(jn_plan *p,jstr *name,int write) {
    if (!name) return 0;
    for (jscope *sc=p->sc;sc;sc=sc->parent) {
        if (sc->with) return 0;
        jprop *v=js_find(sc->vars,name);
        if (!v) continue;
        if (write && (!(v->flags & JP_WRITE) ||
                      (v->v.t!=JS_NUM && v->v.t!=JS_UNDEF))) return 0;
        return &v->v;
    }
    return 0;
}
static int jn_emit(jn_plan *p,int op,jval *slot,double d,int delta) {
    if (p->count>=80 || p->depth+delta>24 || p->depth+delta<0) return 0;
    if ((op==JN_STORE || op==JN_WRITE) && ++p->writes>12) return 0;
    jn_op *out=&p->ops[p->count++];
    out->op=op;
    if (op!=JN_LITERAL) out->slot=slot;
    else out->number=d;
    p->depth+=delta;
    return 1;
}

/* A loop bound can be written as arithmetic on literals. Folding
   these operations cannot call JS or observe a mutable binding. */
static int jn_constant(jn_plan *p,int index,double *value,int depth) {
    if (index<0 || depth>=12 || ++p->cost>96 || js_stack_low(p->J)) return 0;
    jnode *x=p->J->nodes+index;
    if (x->kind==N_NUM) { *value=x->num; return 1; }
    if (x->kind==N_UNARY && (x->op==OP_NEG || x->op==OP_POS)) {
        if (!jn_constant(p,x->a,value,depth+1)) return 0;
        if (x->op==OP_NEG) *value=-*value;
        return 1;
    }
    if (x->kind!=N_BINARY || x->op<OP_ADD || x->op>OP_MOD) return 0;
    double a,b;
    if (!jn_constant(p,x->a,&a,depth+1) || !jn_constant(p,x->b,&b,depth+1)) return 0;
    jval n=js_binary(p->J,(jop)x->op,js_num(a),js_num(b),x->line);
    if (n.t!=JS_NUM) return 0;
    *value=n.num;
    return 1;
}

static int jn_number(jn_plan *p,int index) {
    if (index<0 || ++p->cost>96 || js_stack_low(p->J)) return 0;
    jnode *nodes=p->J->nodes,*x=nodes+index;
    if (x->kind==N_NUM) return jn_emit(p,JN_LITERAL,0,x->num,1);
    if (x->kind==N_IDENT) {
        jval *v=jn_variable(p,x->str,0);
        return v && (v->t==JS_NUM || v->t==JS_UNDEF) && jn_emit(p,JN_LOCAL,v,0,1);
    }
    if (x->kind==N_UNARY || x->kind==N_BINARY) {
        int cost=p->cost;
        double value;
        if (jn_constant(p,index,&value,0)) return jn_emit(p,JN_LITERAL,0,value,1);
        p->cost=cost;
    }
    if (x->kind==N_BINARY) {
        int op=x->op==OP_ADD?JN_ADD:x->op==OP_SUB?JN_SUB:
               x->op==OP_MUL?JN_MUL:x->op==OP_MOD?JN_REM:-1;
        return op>=0 && jn_number(p,x->a) && jn_number(p,x->b) && jn_emit(p,op,0,0,-1);
    }
    if (x->kind==N_SEQ && x->c>=0)
        return jn_number(p,x->a) && jn_emit(p,JN_DROP,0,0,-1) && jn_number(p,x->c);
    if (x->a<0) return 0;
    jnode *left=nodes+x->a;
    if ((x->kind==N_MEMBER || (x->kind==N_INDEX && x->b>=0 && nodes[x->b].kind==N_STR)) &&
        left->kind==N_IDENT && !(x->flags & NF_PRIVATE) &&
        js_str_is(x->kind==N_MEMBER?x->str:nodes[x->b].str,"length")) {
        jval *v=jn_variable(p,left->str,0);
        if (!v || v->t!=JS_STR || v->str==p->J->append_string) return 0;
        return jn_emit(p,JN_LITERAL,0,js_units(v->str),1);
    }
    if (x->kind==N_CALL && x->b>=0 && nodes[x->b].b<0 &&
        (left->kind==N_MEMBER || left->kind==N_INDEX) && left->a>=0 &&
        nodes[left->a].kind==N_IDENT && !(left->flags & NF_PRIVATE)) {
        jstr *key=left->kind==N_MEMBER?left->str:
            left->b>=0 && nodes[left->b].kind==N_STR ? nodes[left->b].str : 0;
        jval *v=jn_variable(p,nodes[left->a].str,0);
        if (!v || v->t!=JS_STR || v->str==p->J->append_string || !js_ubytes(v->str) ||
            !key || !js_str_is(key,"charCodeAt") ||
            !js_proto_value_is(p->J,p->J->p_string,key,nat_str_charcode)) return 0;
        return jn_number(p,nodes[x->b].a) && jn_emit(p,JN_CODE,v,0,0);
    }
    if (x->kind==N_INDEX && left->kind==N_IDENT) {
        jval *v=jn_variable(p,left->str,0);
        return v && js_is_obj(*v) && v->obj->kind==JO_ARRAY && !(v->obj->flags & JOF_PROXY) &&
               jn_number(p,x->b) && jn_emit(p,JN_LOAD,v,0,0);
    }
    if (x->kind!=N_ASSIGN || x->op!=OP_ASSIGN) return 0;
    if (left->kind==N_IDENT) {
        jval *v=jn_variable(p,left->str,1);
        return v && jn_number(p,x->b) && jn_emit(p,JN_STORE,v,0,0);
    }
    if (left->kind!=N_INDEX || left->a<0 || nodes[left->a].kind!=N_IDENT) return 0;
    jval *v=jn_variable(p,nodes[left->a].str,0);
    return v && js_is_obj(*v) && v->obj->kind==JO_ARRAY && !(v->obj->flags & (JOF_FROZEN|JOF_PROXY)) &&
           jn_number(p,left->b) && jn_number(p,x->b) && jn_emit(p,JN_WRITE,v,0,-1);
}

static int jn_statement(jn_plan *p,int index) {
    if (index<0 || ++p->cost>96 || js_stack_low(p->J)) return 0;
    jnode *nodes=p->J->nodes,*x=nodes+index;
    if (x->kind==N_EXPRSTMT)
        return jn_number(p,x->a) && jn_emit(p,JN_RESULT,0,0,-1);
    if (x->kind==N_BLOCK && !(x->flags & NF_SCOPE)) {
        for (int k=x->a;k>=0;k=nodes[k].b)
            if (!jn_statement(p,nodes[k].a)) return 0;
        return 1;
    }
    if (x->kind==N_VAR && x->d==VK_VAR) {
        for (int k=x->a;k>=0;k=nodes[k].b) {
            jval *v=jn_variable(p,nodes[k].str,1);
            if (!v || !jn_number(p,nodes[k].a) || !jn_emit(p,JN_STORE,v,0,0) ||
                !jn_emit(p,JN_DROP,0,0,-1)) return 0;
        }
        return 1;
    }
    return 0;
}

/* Only commit complete iterations. If a slot is missing, or an operand
   needs JS conversion, roll back this iteration and resume at its test. */
static JS_NOINLINE int js_counted_loop(jctx *J,jscope *scope,int test,int step,int body) {
    if (J->sig!=JS_OK || test<0 || step<0 || J->with_used || !J->depth || J->eval_depth ||
        js_stack_low(J)) return 0;
    jnode *nodes=J->nodes,*c=nodes+test,*s=nodes+step;
    if (c->kind!=N_BINARY || c->op!=OP_LT || c->a<0 || c->b<0 ||
        nodes[c->a].kind!=N_IDENT ||
        (s->kind!=N_PREINC && s->kind!=N_POSTINC) || s->op!=OP_INC || s->a<0 ||
        nodes[s->a].kind!=N_IDENT || !js_str_eq(nodes[s->a].str,nodes[c->a].str)) return 0;
    jn_plan p;
    p.J=J; p.sc=scope; p.count=p.depth=p.writes=0; p.cost=5;
    jval *counter=jn_variable(&p,nodes[c->a].str,1);
    double end;
    jval *limit=0;
    if (nodes[c->b].kind==N_IDENT) {
        limit=jn_variable(&p,nodes[c->b].str,0);
        if (!limit || limit->t!=JS_NUM) return 0;
        end=limit->num;
    } else if (!jn_constant(&p,c->b,&end,0)) return 0;
    if (!counter || counter->t!=JS_NUM || !(end-counter->num>=16 && end-counter->num<=65536) ||
        !jn_statement(&p,body) || p.depth || !p.count) return 0;
    double a[24];
    struct { jval *slot; jval old; } undo[12];
    while (counter->num<(limit ? limit->num : end)) {
        int sp=0,n=0;
        jval completion=J->ret;
        for (int k=0;k<p.count;k++) {
            jn_op *ins=p.ops+k;
            jval *v=ins->op==JN_LITERAL ? 0 : ins->slot;
            switch (ins->op) {
            case JN_LITERAL: a[sp++]=ins->number;break;
            case JN_LOCAL: if (v->t!=JS_NUM) goto resume; a[sp++]=v->num;break;
            case JN_CODE: {
                double i=a[sp-1];
                if (!(i>=0 && i<v->str->len)) goto resume;
                a[sp-1]=(u8)v->str->s[(u32)i];break;
            }
            case JN_LOAD: case JN_WRITE: case JN_STORE:
                if (ins->op!=JN_STORE) {
                    double i=a[sp-(ins->op==JN_LOAD?1:2)];
                    /* A final, standalone append cannot need rollback.
                       Growing the array could invalidate earlier undo slots,
                       so take the ordinary path for compound updates. */
                    if (ins->op==JN_WRITE && !n && k+2==p.count &&
                        p.ops[k+1].op==JN_RESULT && i==v->obj->len &&
                        !(v->obj->flags & JOF_NOEXT) && v->obj->proto==J->p_array) {
                        if (!js_arr_set(J,v->obj,(u32)i,js_num(a[sp-1]))) {
                            if (J->sig!=JS_OK) return 1;
                            goto resume;
                        }
                        if (J->sig!=JS_OK) return 1;
                        sp--; a[sp-1]=a[sp];
                        break;
                    }
                    if (!(i>=0 && i<v->obj->len && i==(double)(u32)i)) goto resume;
                    v=&v->obj->items[(u32)i];
                    if (v->t!=JS_NUM) goto resume;
                    if (ins->op==JN_LOAD) {a[sp-1]=v->num; break;}
                    sp--;a[sp-1]=a[sp];
                }
                undo[n].slot=v;undo[n++].old=*v;
                *v=js_num(a[sp-1]);break;
            case JN_ADD: sp--;a[sp-1]+=a[sp];break;
            case JN_SUB: sp--;a[sp-1]-=a[sp];break;
            case JN_MUL: sp--;a[sp-1]*=a[sp];break;
            case JN_REM: {
                sp--;
                double x=a[sp-1],y=a[sp];
                if (!(x>=0 && x<=4294967295.0 && y>=1 && y<=4294967295.0 &&
                      x==(double)(u32)x && y==(double)(u32)y)) goto resume;
                if (x!=0) a[sp-1]=(u32)x%(u32)y;
                break;
            }
            case JN_DROP: sp--;break;
            case JN_RESULT: completion=js_num(a[--sp]);break;
            }
        }
        J->ret=completion;
        counter->num++;
        /* Do not jump over the interpreter's clock and playback checks. */
        if (!js_charge(J,(u32)p.cost)) return 1;
        continue;
resume:
        while (n>0) { --n; *undo[n].slot=undo[n].old; }
        return 0;
    }
    return 1;
}

/* Short scanner loops usually have no count. Each trip reads a character,
   updates a few numbers and branches on a delimiter. Allocating a lexical
   environment and a property table for every character costs more than
   the arithmetic. Keep primitive values in a small scratch scope instead.

   Nothing here can call back into JS. Publish only whole iterations. If a
   branch needs the normal interpreter, it sees the original bindings and
   completion value from the beginning of that iteration. */
typedef struct {
    jstr *name;
    jval value;
    jprop *outer;
    int writable, dirty;
} jn_binding;

typedef struct {
    jctx *J;
    jscope *scope;
    jn_binding slots[16];
    int count, locals, cost, done;
    jval result;
} jn_scan;

static jn_binding *jn_lookup(jn_scan *p,jstr *name) {
    if (!name) return 0;
    for (int i=0;i<p->count;i++)
        if (js_str_eq(p->slots[i].name,name)) return p->slots+i;
    if (p->count>=16) return 0;
    for (jscope *sc=p->scope;sc && sc!=p->J->global;sc=sc->parent) {
        if (sc->with) return 0;
        jprop *v=js_find(sc->vars,name);
        if (!v) continue;
        if (v->v.t!=JS_NUM && v->v.t!=JS_BOOL && v->v.t!=JS_STR) return 0;
        jn_binding *b=p->slots+p->count++;
        b->name=name;
        b->value=v->v;
        b->outer=v;
        b->writable=v->flags & JP_WRITE;
        b->dirty=0;
        return b;
    }
    return 0;
}

static int jn_read(jn_scan *p,int node,int depth,jval *out) {
    if (node<0 || depth>8 || ++p->cost>96) return 0;
    jnode *nodes=p->J->nodes,*x=nodes+node;
    if (x->kind==N_NUM) { *out=js_num(x->num); return 1; }
    if (x->kind==N_TRUE || x->kind==N_FALSE) { *out=js_bool(x->kind==N_TRUE); return 1; }
    if (x->kind==N_IDENT) {
        jn_binding *b=jn_lookup(p,x->str);
        if (!b || (b->value.t!=JS_NUM && b->value.t!=JS_BOOL)) return 0;
        *out=b->value;
        return 1;
    }
    if (x->a<0) return 0;
    jnode *lhs=nodes+x->a;
    if (x->kind==N_POSTINC || x->kind==N_PREINC) {
        if (lhs->kind!=N_IDENT) return 0;
        jn_binding *b=jn_lookup(p,lhs->str);
        if (!b || !b->writable || b->value.t!=JS_NUM) return 0;
        *out=b->value;
        b->value.num+=x->op==OP_INC ? 1 : -1;
        b->dirty=1;
        if (x->kind==N_PREINC) *out=b->value;
        return 1;
    }
    if (x->kind==N_BINARY && (x->op==OP_ADD || x->op==OP_SUB || x->op==OP_MUL ||
                              (x->op>=OP_LT && x->op<=OP_SNE))) {
        jval a,b;
        if (!jn_read(p,x->a,depth+1,&a) || a.t!=JS_NUM ||
            !jn_read(p,x->b,depth+1,&b) || b.t!=JS_NUM) return 0;
        *out=js_binary(p->J,(jop)x->op,a,b,x->line);
        return 1;
    }
    if (x->kind==N_CALL && lhs->kind==N_MEMBER && !(lhs->flags & NF_PRIVATE) &&
        lhs->a>=0 && nodes[lhs->a].kind==N_IDENT && x->b>=0 && nodes[x->b].b<0 &&
        js_str_is(lhs->str,"charCodeAt") && p->J->depth<JS_DEPTH_CAP) {
        jn_binding *b=jn_lookup(p,nodes[lhs->a].str);
        if (!b || b->value.t!=JS_STR || b->value.str==p->J->append_string ||
            !js_proto_value_is(p->J,p->J->p_string,lhs->str,nat_str_charcode)) return 0;
        jstr *str=b->value.str;
        jval index;
        p->cost++; /* receiver */
        if (!js_ubytes(str) || !jn_read(p,nodes[x->b].a,depth+1,&index) ||
            index.t!=JS_NUM || !(index.num>=0 && index.num<str->len)) return 0;
        *out=js_num((u8)str->s[(u32)index.num]);
        return 1;
    }
    return 0;
}

static int jn_scan_statement(jn_scan *p,int node,int depth) {
    if (node<0 || depth>8 || ++p->cost>96) return 0;
    jnode *nodes=p->J->nodes,*x=nodes+node;
    if (x->kind==N_BREAK && !x->str) { p->done=1; return 1; }
    if (x->kind==N_IF) {
        jval c;
        if (!jn_read(p,x->a,0,&c)) return 0;
        int branch=js_to_bool(c) ? x->b : x->c;
        return branch<0 || jn_scan_statement(p,branch,depth+1);
    }
    if (x->kind==N_BLOCK && (!depth || !(x->flags & NF_SCOPE))) {
        for (int k=x->a;k>=0 && !p->done;k=nodes[k].b)
            if (!jn_scan_statement(p,nodes[k].a,depth+1)) return 0;
        return 1;
    }
    if (x->kind==N_VAR && depth==1) {
        for (int k=x->a;k>=0;k=nodes[k].b) {
            jn_binding *b=jn_lookup(p,nodes[k].str);
            if (!b || b->outer || !jn_read(p,nodes[k].a,0,&b->value)) return 0;
        }
        return 1;
    }
    if (x->kind!=N_EXPRSTMT || x->a<0) return 0;
    jnode *e=nodes+x->a;
    if (e->kind!=N_ASSIGN) return jn_read(p,x->a,0,&p->result);
    if (e->a<0 || nodes[e->a].kind!=N_IDENT || e->op<OP_ASSIGN || e->op>OP_MULEQ) return 0;
    jn_binding *b=jn_lookup(p,nodes[e->a].str);
    if (!b || !b->writable || (b->value.t!=JS_NUM && b->value.t!=JS_BOOL)) return 0;
    jval old=b->value,r;
    p->cost++;
    if (!jn_read(p,e->b,0,&r)) return 0;
    if (e->op!=OP_ASSIGN) {
        if (old.t!=JS_NUM || r.t!=JS_NUM) return 0;
        r.num=e->op==OP_ADDEQ ? old.num+r.num : e->op==OP_SUBEQ ? old.num-r.num : old.num*r.num;
    }
    p->result=b->value=r;
    b->dirty=1;
    return 1;
}

static JS_NOINLINE int jn_scan_loop(jctx *J,jscope *scope,int body,int test_cost) {
    if (!J->depth || J->eval_depth || J->with_used || J->sig!=JS_OK || js_stack_low(J)) return 0;
    jnode *nodes=J->nodes;
    if (body<0 || nodes[body].kind!=N_BLOCK || !(nodes[body].flags & NF_SCOPE)) return 0;
    jn_scan p;
    p.J=J; p.scope=scope; p.count=0;
    /* Reserve all names up front. Reading a binding before its declaration
       must still raise the normal temporal dead zone error. */
    int budget=48;
    for (int k=nodes[body].a;k>=0;k=nodes[k].b) {
        if (--budget<0 || nodes[k].a<0) return 0;
        jnode *v=nodes+nodes[k].a;
        if (v->kind==N_IF || v->kind==N_EXPRSTMT || v->kind==N_BREAK) continue;
        if (v->kind!=N_VAR || (v->d!=VK_LET && v->d!=VK_CONST)) return 0;
        for (int j=v->a;j>=0;j=nodes[j].b) {
            jstr *name=nodes[j].str;
            if (p.count>=16 || !name || nodes[j].a<0) return 0;
            for (int i=0;i<p.count;i++) if (js_str_eq(p.slots[i].name,name)) return 0;
            jn_binding *b=p.slots+p.count++;
            b->name=name; b->outer=0; b->writable=v->d==VK_LET;
        }
    }
    if (!p.count) return 0;
    p.locals=p.count;
    for (;;) {
        for (int i=0;i<p.locals;i++) p.slots[i].value=js_hole();
        p.cost=test_cost;
        p.done=0;
        p.result=J->ret;
        if (!jn_scan_statement(&p,body,0)) return 0;
        for (int i=p.locals;i<p.count;i++) {
            jn_binding *b=p.slots+i;
            if (b->dirty) { b->outer->v=b->value; b->dirty=0; }
        }
        J->ret=p.result;
        if (!js_charge(J,(u32)(p.cost+!p.done)) || p.done) return 1;
    }
}
