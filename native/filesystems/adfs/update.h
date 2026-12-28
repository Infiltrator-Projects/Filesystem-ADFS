/* SPDX-License-Identifier: GPL-3.0-or-later */
static int writable(Volume *v)
{
    if(!v)return IFS_FS_INVALID;
    if(v->host.capabilities&IFS_FS_HOST_READ_ONLY)return IFS_FS_ACCESS;
    return v->dirty||v->plan?IFS_FS_BUSY:0;
}
static int offline_mount(const IfsFsHostRuntimeV2 *h,void **out,IfsFsVolumeInfoV2 *o)
{
    if(!out||!o||o->structure_bytes<sizeof(*o))return IFS_FS_INVALID;
    *out=NULL;if(!ifs_fs_host_v2_valid(h))return IFS_FS_INVALID;
    int writer=!(h->capabilities&IFS_FS_HOST_READ_ONLY);
    for(unsigned i=0;i<SLOTS;i++)if(slots[i].token&&
        (writer||!(slots[i].host.capabilities&IFS_FS_HOST_READ_ONLY)))return IFS_FS_BUSY;
    if(!writer)return mount_impl(h,out,o);
    if(generation==UINTPTR_MAX)return IFS_FS_BUSY;
    Volume v={0};int rc=discover(h,&v);if(rc)return rc;
    v.state=reserve(&v,sizeof(State));
    if(!v.state){dispose(&v);return IFS_FS_NO_MEMORY;}
    rc=inspect(&v,v.state,&v.dirty);
    if(rc){dispose(&v);return rc;}
    v.token=++generation;slots[0]=v;*out=(void *)v.token;info(&v,o);return 0;
}
static State *clone_state(const Volume *v)
{
    State *s=reserve(v,sizeof(*s));if(s)copy(s,v->state,sizeof(*s));
    return s;
}
/* Rebuild the same traversal index that load_map constructs on remount.
 * Allocation, reads and defrag always see the identical ordered runs. */
static void index_map(Volume *v,const State *s)
{
    v->free_bytes=0;v->count=0;
    for(unsigned z=0;z<s->zones;z++){
        v->zone[z].first=v->count;
        unsigned end=stop(s,z);
        for(unsigned b=base(z);b<end;){
            unsigned id=s->owner[b],next=b+1;
            while(next<end&&s->owner[next]==id)next++;
            uint64_t n=(uint64_t)(next-b)*UNIT;
            v->frags[v->count++]=(Fragment){(uint64_t)b*UNIT,n,id,z,!id};
            if(!id)v->free_bytes+=n;
            b=next;
        }
        v->zone[z].count=v->count-v->zone[z].first;
    }
}
/* The secondary map receives the final allocation first. The primary
 * holds both generations until the new directory is durable. A barrier
 * failure invalidates this writer until a new mount reads the disk. */
static int publish(Volume *v,State *next)
{
    State *old=v->state,*both=clone_state(v);
    if(!both){release(v,next);return IFS_FS_NO_MEMORY;}
    for(unsigned b=0;b<old->total;b++)if(next->owner[b]){
        if(old->owner[b]&&old->owner[b]!=next->owner[b]){
            release(v,both);release(v,next);return IFS_FS_CORRUPT;
        }
        both->owner[b]=next->owner[b];
    }
    next->seq++;
    v->dirty=2;
    int rc=barrier(v);
    if(!rc)rc=write_map(v,old,next,1);
    if(!rc)rc=barrier(v);
    if(!rc)rc=write_map(v,old,both,0);
    if(!rc)rc=barrier(v);
    if(!rc)rc=publish_root(v,next);
    if(!rc)rc=barrier(v);
    if(!rc)rc=write_map(v,both,next,0);
    if(!rc)rc=barrier(v);
    release(v,both);
    if(rc)release(v,next);
    else{index_map(v,next);v->state=next;release(v,old);v->dirty=0;}
    return rc;
}
static int recover_impl(void *handle,uint32_t flags,uint64_t *count)
{
    if(!count||flags)return IFS_FS_INVALID;
    *count=0;Volume *v=mounted(handle);
    if(!v)return IFS_FS_INVALID;
    if(v->host.capabilities&IFS_FS_HOST_READ_ONLY)return IFS_FS_ACCESS;
    if(v->plan||v->dirty==2)return IFS_FS_BUSY;
    if(!v->dirty)return 0;
    State *s=v->state;
    v->dirty=2;
    int rc=write_map(v,NULL,s,1);
    if(!rc)rc=barrier(v);
    if(!rc)rc=write_map(v,NULL,s,0);
    if(!rc)rc=barrier(v);
    if(!rc){
        index_map(v,s);
        uint64_t errors=0;rc=check_impl(handle,0,&errors);
        if(!rc){v->dirty=0;*count=1;}
    }
    return rc;
}
static int sync_impl(void *handle)
{
    Volume *v=mounted(handle);int rc=writable(v);
    return rc?rc:barrier(v);
}
static int lookup(const State *s,const char *path,unsigned *len)
{
    if(!path||*path!='/')return -2;
    unsigned n=0;while(path[n+1]&&n<=NAME_LIMIT)n++;
    if(!legal(path+1,n))return -2;
    *len=n;
    for(unsigned i=0;i<FILES;i++)if(s->file[i].len==n&&eq(s->file[i].name,path+1,n))
        return (int)i;
    return -1;
}
static unsigned spare_id(const State *s)
{
    unsigned taken[LAST_ID+1]={0};
    for(unsigned i=0;i<FILES;i++)taken[s->file[i].id]=1;
    for(unsigned id=3;id<=LAST_ID;id++)if(!taken[id])return id;
    return 0;
}
static unsigned find_space(const State *s,unsigned start,unsigned n)
{
    unsigned free=0;
    for(unsigned b=start;b<s->total;b++){
        if(s->owner[b])free=0;
        else if(++free==n)return b+1-n;
    }
    return 0;
}
static void stamp(const Volume *v,File *f)
{
    uint64_t t=v->host.realtime_ns?v->host.realtime_ns(v->host.context)/10000000:0;
    t+=UINT64_C(220898880000);
    f->load=0xfffffd00u|(unsigned)((t>>32)&255);f->exec=(unsigned)t;
}
static int change_entry(void *h,const char *src,const char *dest,uint32_t type)
{
    Volume *v=mounted(h);int rc=writable(v);if(rc)return rc;
    if(type!=IFS_FS_ENTRY_FILE)return IFS_FS_UNSUPPORTED;
    unsigned n=0;State *s=v->state;
    int i=lookup(s,src,&n);
    if(i==-2)return IFS_FS_INVALID;
    if(dest){
        if(i<0)return IFS_FS_NOT_FOUND;
        int other=lookup(s,dest,&n);
        if(other==-2)return IFS_FS_INVALID;
        if(other>=0&&other!=i)return IFS_FS_EXISTS;
    }else{
        if(i>=0)return IFS_FS_EXISTS;
        for(i=0;i<FILES&&s->file[i].id;i++){}
        if(i==FILES)return IFS_FS_NO_SPACE;
    }
    State *next=clone_state(v);if(!next)return IFS_FS_NO_MEMORY;
    File *f=next->file+i;
    if(!dest){
        unsigned b=find_space(next,1,1);
        if(!b){release(v,next);return IFS_FS_NO_SPACE;}
        f->id=spare_id(s);f->attr=3;stamp(v,f);next->owner[b]=(uint8_t)f->id;
    }
    f->len=n;copy(f->name,(dest?dest:src)+1,n+1);
    return publish(v,next);
}
static int remove_impl(void *h,const char *path)
{
    Volume *v=mounted(h);int rc=writable(v);if(rc)return rc;
    unsigned n=0;int i=lookup(v->state,path,&n);
    if(i<0)return i==-2?IFS_FS_INVALID:IFS_FS_NOT_FOUND;
    State *s=clone_state(v);if(!s)return IFS_FS_NO_MEMORY;
    File *f=s->file+i;
    for(unsigned b=0;b<s->total;b++)if(s->owner[b]==f->id)s->owner[b]=0;
    zero(f,sizeof(*f));return publish(v,s);
}
