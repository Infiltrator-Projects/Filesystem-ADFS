/* SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct {unsigned file,start,count,gap,size,move;} Move;
typedef struct {uintptr_t id;unsigned done,n;Move move[FILES];} Plan;
static uintptr_t token;
static int plan_impl(void *p,const char *path,uint32_t policy,void **out)
{
    if(!out)return IFS_FS_INVALID;
    *out=NULL;
    if(!path||path[0]!='/'||(policy&&policy!=10))return IFS_FS_INVALID;
    Volume *v=mounted(p);if(!v)return IFS_FS_INVALID;
    if(v->dirty||v->plan||token==UINTPTR_MAX)return IFS_FS_BUSY;
    /* Reader mounts have no writer state. Inspect the native profile
     * in an independent snapshot and refuse pending recovery. */
    int rc=0;
    State *s=v->state?clone_state(v):reserve(v,sizeof(*s));
    if(!s)return IFS_FS_NO_MEMORY;
    if(!v->state){
        int pending=0;rc=inspect(v,s,&pending);
        if(rc||pending){release(v,s);return rc?rc:IFS_FS_BUSY;}
    }
    Plan *q=reserve(v,sizeof(*q));if(!q){release(v,s);return IFS_FS_NO_MEMORY;}
    zero(q,sizeof(*q));
    unsigned len=0;
    int only=path[1]?lookup(s,path,&len):-1;
    if(path[1]&&only<0)rc=only==-2?IFS_FS_INVALID:IFS_FS_NOT_FOUND;
    for(unsigned i=0;!rc&&i<FILES;i++){
        File *f=s->file+i;
        if(!f->size||(only>=0&&(unsigned)only!=i))continue;
        unsigned n=groups(f->size),gap=policy?(n+9)/10:0;
        unsigned b=first_group(s,f->id);
        unsigned move=!contiguous(s,f->id,b,n)||!vacant(s,b+n,gap);
        if(move){
            b=find_space(s,1,n+gap);
            if(!b){rc=IFS_FS_NO_SPACE;break;}
        }
        for(unsigned j=move?0:n;j<n+gap;j++)s->owner[b+j]=1;
        q->move[q->n++]=(Move){i,b,n,gap,f->size,move};
    }
    release(v,s);
    if(rc)release(v,q);
    else{v->plan=q;q->id=++token;*out=(void *)q->id;}
    return rc;
}
static int run_plan(void *p,void *identity,uint64_t *moved)
{
    Volume *v=mounted(p);if(!v||!v->plan)return IFS_FS_INVALID;
    Plan *q=v->plan;
    if(q->id!=(uintptr_t)identity)return IFS_FS_INVALID;
    if((v->host.capabilities&IFS_FS_HOST_READ_ONLY)||!v->state)return IFS_FS_ACCESS;
    if(v->dirty||(!moved&&q->done!=q->n))return IFS_FS_BUSY;
    State *s=v->state;
    if(!moved){
        uint64_t errors=0;
        int rc=check_impl(p,0,&errors);if(rc)return rc;
    }
    for(unsigned j=0;j<q->n;j++){
        const Move *x=q->move+j;
        const File *f=s->file+x->file;
        if(f->size!=x->size)return IFS_FS_BUSY;
        if(moved&&j==q->done&&x->move){
            if(!vacant(s,x->start,x->count+x->gap))return IFS_FS_BUSY;
            int rc=replace(v,x->file,0,NULL,0,x->start,x->size);if(rc)return rc;
            *moved+=x->size;s=v->state;f=s->file+x->file;
        }
        if(!contiguous(s,f->id,x->start,x->count)||
           !vacant(s,x->start+x->count,x->gap))return IFS_FS_CORRUPT;
        if(moved&&j==q->done)q->done++;
    }
    return IFS_FS_OK;
}
static int execute_impl(void *h,void *id,uint64_t *bytes)
{
    if(!bytes)return IFS_FS_INVALID;
    *bytes=0;return run_plan(h,id,bytes);
}
static void file_release(void *h,void *id)
{
    if(!enter())return;
    Volume *v=mounted(h);Plan *p=v?v->plan:NULL;
    if(p&&p->id==(uintptr_t)id){v->plan=NULL;release(v,p);}
    (void)leave(0);
}
