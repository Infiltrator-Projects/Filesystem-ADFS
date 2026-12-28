/* SPDX-License-Identifier: GPL-3.0-or-later */
static int vacant(const State *s,unsigned b,unsigned n)
{
    if(!b||b>s->total||n>s->total-b)return 0;
    for(unsigned i=0;i<n;i++)if(s->owner[b+i])return 0;
    return 1;
}
static unsigned first_group(const State *s,unsigned id)
{
    for(unsigned b=1;b<s->total;b++)if(s->owner[b]==id)return b;
    return 0;
}
static int contiguous(const State *s,unsigned id,unsigned b,unsigned n)
{
    if(!b||b>=s->total||n>s->total-b)return 0;
    for(unsigned i=0;i<n;i++)if(s->owner[b+i]!=id)return 0;
    return 1;
}
/* Append only into storage past EOF. Overwrites and relocations take
 * a fresh fragment ID and never overwrite bytes needed by the old root. */
static int replace(Volume *v,unsigned i,unsigned offset,const void *src,
                   unsigned len,unsigned destination,unsigned size)
{
    State *old=v->state,*s=clone_state(v);if(!s)return IFS_FS_NO_MEMORY;
    const File *prior=old->file+i;
    File *f=s->file+i;
    unsigned n=groups(size),was=groups(prior->size),start=0;
    int append=!destination&&offset>=prior->size&&size>=prior->size;
    if(append){
        unsigned last=s->total;
        while(last&&s->owner[last-1]!=f->id)last--;
        if(!last){release(v,s);return IFS_FS_CORRUPT;}
        unsigned extra=n-was;
        if(extra){
            start=find_space(s,last,extra);
            if(!start)append=0;
            else for(unsigned b=0;b<extra;b++)s->owner[start+b]=(uint8_t)f->id;
        }
    }
    if(!append){
        start=destination?destination:find_space(s,1,n);
        if(!vacant(s,start,n)){release(v,s);return IFS_FS_NO_SPACE;}
        f->id=spare_id(s);
        for(unsigned b=1;b<s->total;b++)if(s->owner[b]==prior->id)s->owner[b]=0;
        for(unsigned b=0;b<n;b++)s->owner[start+b]=(uint8_t)f->id;
    }
    uint8_t *buf=reserve(v,UNIT);
    if(!buf){release(v,s);return IFS_FS_NO_MEMORY;}
    Node node={.id=prior->id<<8,.bytes=prior->size,.type=IFS_FS_ENTRY_FILE};
    unsigned logical=0;int rc=0;
    for(unsigned b=1;b<s->total&&logical<size;b++){
        if(s->owner[b]!=f->id)continue;
        unsigned end=logical+UNIT;if(end>size)end=size;
        if(append&&end<=prior->size){logical=end;continue;}
        unsigned begin=append&&logical<prior->size?prior->size:logical;
        unsigned bytes=end-begin;
        zero(buf,bytes);
        if(begin<prior->size){
            unsigned take=prior->size-begin;if(take>bytes)take=bytes;
            rc=file_read(v,&node,begin,buf,take);if(rc)break;
        }
        if(len&&offset<end&&offset+len>begin){
            unsigned a=offset>begin?offset:begin;
            unsigned stop_at=offset+len<end?offset+len:end;
            copy(buf+(a-begin),(const uint8_t *)src+(a-offset),stop_at-a);
        }
        rc=put_raw(v,(uint64_t)b*UNIT+(begin-logical),buf,bytes);if(rc)break;
        logical=end;
    }
    release(v,buf);
    if(rc||logical!=size){release(v,s);return rc?rc:IFS_FS_CORRUPT;}
    f->size=size;
    if(!destination)stamp(v,f);
    return publish(v,s);
}
static int change_data(void *h,const char *path,uint64_t at,const void *data,uint32_t n,int trunc)
{
    Volume *v=mounted(h);int rc=writable(v);if(rc)return rc;
    if(n&&!data)return IFS_FS_INVALID;
    if(at>v->bytes||n>v->bytes-at)return IFS_FS_NO_SPACE;
    State *s=v->state;unsigned len=0;
    int i=lookup(s,path,&len);
    if(i<0)return i==-2?IFS_FS_INVALID:IFS_FS_NOT_FOUND;
    unsigned size=s->file[i].size;
    if((!trunc&&!n)||(trunc&&at==size))return 0;
    if(trunc||at+n>size)size=(unsigned)(at+n);
    return replace(v,(unsigned)i,(unsigned)at,data,n,0,size);
}
