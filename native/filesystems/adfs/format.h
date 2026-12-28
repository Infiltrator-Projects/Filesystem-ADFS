/* SPDX-License-Identifier: GPL-3.0-or-later */
static int inspect(const Volume *v,State *s,int *pending)
{
    *pending=0;int rc=geometry(v,s);if(rc)return rc;
    if(v->root!=s->root_id||v->bytes!=v->host.volume_bytes||v->root_size!=DIR||
       v->variant!=2||v->map_addr!=(uint64_t)s->mid*UNIT||v->zones!=s->zones||
       v->block!=ZONE||v->share!=4||v->idlen!=15||v->unit!=ZONE)return IFS_FS_UNSUPPORTED;
    uint8_t raw[DIR],wanted[DIR];
    rc=rd(v,3072,raw,512);if(rc)return rc;
    copy(s->record+20,raw+468,12);
    if(!same(s->record,raw+448,DR))return IFS_FS_UNSUPPORTED;
    rc=rd(v,(uint64_t)s->root*UNIT,raw,DIR);if(rc)return rc;
    unsigned count=le32(raw+16),heap=32+28*count;
    if(count>FILES||le32(raw+8)!=1)return IFS_FS_UNSUPPORTED;
    unsigned needed[LAST_ID+1]={0};
    s->seq=raw[0];
    for(unsigned i=0;i<count;i++){
        const uint8_t *e=raw+32+28*i;File *f=s->file+i;
        f->load=le32(e);f->exec=le32(e+4);f->size=le32(e+8);
        unsigned address=le32(e+12),offset=le32(e+24);
        f->id=address>>8;f->attr=le32(e+16);f->len=le32(e+20);
        if(f->id<3||f->id>LAST_ID||(address&255)||f->attr!=3||
           f->len>NAME_LIMIT||offset>DIR-8-heap||f->len>DIR-8-heap-offset)
            return IFS_FS_UNSUPPORTED;
        if(needed[f->id]||f->size>v->bytes)return IFS_FS_CORRUPT;
        needed[f->id]=groups(f->size);
        rc=decode_name(raw+heap+offset,f->len,f->name);if(rc)return rc;
        if(!legal(f->name,f->len))return IFS_FS_UNSUPPORTED;
        if(i&&compare_names(f-1,f)>=0)return IFS_FS_CORRUPT;
    }
    directory(s,wanted);
    if(!same(raw,wanted,DIR))return IFS_FS_UNSUPPORTED;
    /* Only accept canonical whole, unshared allocation groups. Neither
     * regular data nor a free chain may overlap boot, maps or root. */
    for(unsigned i=0;i<v->count;i++){
        const Fragment *f=v->frags+i;
        if(f->start%UNIT||f->length%UNIT||(!f->free&&f->id>LAST_ID))
            return IFS_FS_UNSUPPORTED;
        unsigned end=(unsigned)((f->start+f->length)/UNIT);
        if(end>s->total)return IFS_FS_CORRUPT;
        for(unsigned b=(unsigned)(f->start/UNIT);b<end;b++){
            unsigned id=f->free?0:f->id;
            if((s->owner[b]||id<3)&&s->owner[b]!=id)return IFS_FS_CORRUPT;
            s->owner[b]=(uint8_t)id;
        }
    }
    for(unsigned z=0;z<s->zones;z++){
        encode_zone(s,z,wanted);
        rc=rd(v,zone_at(s,0,z),raw,ZONE);if(rc)return rc;
        if(!same(raw,wanted,ZONE))return IFS_FS_CORRUPT;
        rc=rd(v,zone_at(s,1,z),raw,ZONE);if(rc)return rc;
        if(!same(raw,wanted,ZONE))*pending=1;
    }
    /* A relocation can leave both the previous and replacement IDs
     * allocated. Keep every byte covered by a committed directory entry.
     * No write occurs here. Only explicit repair may reclaim surplus. */
    for(unsigned b=0;b<s->total;b++){
        unsigned id=s->owner[b];if(id<3)continue;
        if(needed[id])needed[id]--;
        else{s->owner[b]=0;*pending=1;}
    }
    for(unsigned id=3;id<=LAST_ID;id++)if(needed[id])return IFS_FS_CORRUPT;
    return 0;
}
static int check_impl(void *handle,uint32_t flags,uint64_t *errors)
{
    Volume *v=mounted(handle);
    if(!v||!errors||flags)return IFS_FS_INVALID;
    *errors=0;Volume fresh={0};int pending=0;
    int rc=discover(&v->host,&fresh);
    if(!rc){
        State *s=reserve(v,sizeof(*s));
        if(!s)rc=IFS_FS_NO_MEMORY;
        else{
            rc=inspect(&fresh,s,&pending);
            if(!rc&&pending)rc=IFS_FS_CORRUPT;
            if(!rc&&v->state&&!same(s->owner,((State *)v->state)->owner,s->total))
                rc=IFS_FS_CORRUPT;
            release(v,s);
        }
        dispose(&fresh);
    }
    if(rc==IFS_FS_CORRUPT)*errors=1;
    return rc;
}
static int format_impl(const IfsFsHostRuntimeV2 *h,uint32_t variant,const char *label,uint32_t flags)
{
    if(!ifs_fs_host_v2_valid(h))return IFS_FS_INVALID;
    if(h->capabilities&IFS_FS_HOST_READ_ONLY)return IFS_FS_ACCESS;
    if(variant!=2||flags)return IFS_FS_UNSUPPORTED;
    for(unsigned i=0;i<SLOTS;i++)if(slots[i].token)return IFS_FS_BUSY;
    if(!label||!*label)label="Acorn";
    unsigned n=0;
    while(label[n]){
        if(n>=10||label[n]<33||label[n]>126||label[n]=='/'||label[n]==92)
            return IFS_FS_INVALID;
        n++;
    }
    Volume v={0};
    copy(&v.host,h,h->structure_bytes<sizeof(*h)?h->structure_bytes:sizeof(*h));
    State *s=reserve(&v,sizeof(*s));if(!s)return IFS_FS_NO_MEMORY;
    int rc=geometry(&v,s);
    if(!rc)rc=ifs_fs_host_random_bytes_v2(h,s->record+20,2);
    if(rc){release(&v,s);return rc;}
    copy(s->record+22,label,n);
    uint8_t boot[4096];zero(boot,sizeof(boot));
    rc=put_raw(&v,0,boot,sizeof(boot));
    if(!rc)rc=barrier(&v);
    if(!rc)rc=write_map(&v,NULL,s,1);
    if(!rc)rc=write_map(&v,NULL,s,0);
    if(!rc)rc=publish_root(&v,s);
    if(!rc)rc=barrier(&v);
    copy(boot+448,s->record,DR);boot[511]=checkboot(boot);
    if(!rc)rc=put_raw(&v,3072,boot,512);
    if(!rc)rc=barrier(&v);
    if(!rc){
        Volume result={0};int pending=0;
        rc=discover(h,&result);
        if(!rc)rc=inspect(&result,s,&pending);
        if(!rc&&pending)rc=IFS_FS_CORRUPT;
        dispose(&result);
    }
    release(&v,s);return rc;
}
static int profile(IfsFsFormatProfileV2 *p)
{
    if(!p||p->structure_bytes<sizeof(*p))return IFS_FS_INVALID;
    *p=(IfsFsFormatProfileV2){.structure_bytes=sizeof(*p),
        .flags=IFS_FS_FORMAT_ACCEPTS_LABEL|IFS_FS_FORMAT_REQUIRE_CHECK,
        .format_variant=2,.probe_variant=2,.exact_block_bytes=UNIT,
        .layout=IFS_FS_LAYOUT_MULTI_EXTENT,.minimum_bytes=16u<<20,
        .recommended_bytes=128u<<20,.maximum_bytes=UINT64_C(2)<<30};
    return 0;
}
static const IfsFsFormatProfileOpsV2 format_ops={
    .header={2,sizeof(format_ops),IFS_FS_GROUP_FORMAT_PROFILE,0,IFS_FS_FORMAT_PROFILE_DEFAULT},
    .get_default=profile};
