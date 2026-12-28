/* SPDX-License-Identifier: GPL-3.0-or-later
 * FileCore big directories, two adjacent maps, 1 KiB FileCore sectors
 * and 16-sector allocation groups. One group is exactly the smallest
 * encodable fragment (15 ID bits and its terminator). File IDs in the
 * first zone are visited in physical order, including across zones.
 */
enum { UNIT=16384, ZONE=1024, FULL=510, FIRST=480, LIMIT=131072,
       DIR=2048, FILES=32, LAST_ID=FILES+3, NAME_LIMIT=27 };
typedef struct {
    char name[NAME_LIMIT+1];
    unsigned len,id,size,load,exec,attr;
} File;
typedef struct {
    uint8_t record[DR],seq,owner[LIMIT];
    unsigned total,zones,mid,root,root_id;
    File file[FILES];
} State;
static void p16(uint8_t *p,unsigned x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);}
static void p32(uint8_t *p,unsigned x){p16(p,x);p16(p+2,x>>16);}
static void *reserve(const Volume *v,size_t n){return v->host.allocate(v->host.context,n);}
static void release(const Volume *v,void *p){if(p)v->host.release(v->host.context,p);}
static int barrier(const Volume *v){return v->host.flush(v->host.context)?IFS_FS_IO_ERROR:0;}
static int put_raw(const Volume *v,uint64_t at,const void *src,unsigned n)
{
    if(cancel(v))return IFS_FS_BUSY;
    int rc=ifs_fs_host_write_bytes_v2(&v->host,at,src,n);
    uint8_t buf[4096];const uint8_t *p=src;
    while(!rc&&n){
        unsigned b=n>sizeof(buf)?sizeof(buf):n;
        rc=rd(v,at,buf,b);
        if(!rc&&!same(buf,p,b))rc=IFS_FS_IO_ERROR;
        p+=b;at+=b;n-=b;
    }
    return rc;
}
static unsigned groups(unsigned n){return n?(n-1)/UNIT+1:1;}
static unsigned base(unsigned z){return z?FIRST+(z-1)*FULL:0;}
static unsigned stop(const State *s,unsigned z)
{unsigned b=base(z+1);return b>s->total?s->total:b;}
static int geometry(const Volume *v,State *s)
{
    uint64_t bytes=v->host.volume_bytes;
    if(bytes<(16u<<20)||bytes>UINT64_C(2147483648)||bytes%UNIT)
        return IFS_FS_UNSUPPORTED;
    zero(s,sizeof(*s));s->total=(unsigned)(bytes/UNIT);
    s->zones=1+(s->total-FIRST+FULL-1)/FULL;
    s->mid=base(s->zones/2);
    unsigned maps=(s->zones*2+15)/16;
    s->root=s->mid+maps;s->root_id=0x200+maps+1;
    s->owner[0]=1;
    for(unsigned b=s->mid;b<=s->root;b++)s->owner[b]=2;
    uint8_t *d=s->record;
    d[0]=10;d[1]=32;d[2]=16;d[4]=15;d[5]=10;
    d[9]=(uint8_t)s->zones;p16(d+10,32);p32(d+12,s->root_id);
    p32(d+16,(unsigned)bytes);d[40]=4;d[41]=1;d[42]=(uint8_t)(s->zones>>8);
    p32(d+44,1);p32(d+48,DIR);
    return 0;
}
/* The zone chain stores bit distances from each free fragment to its
 * successor. The first link starts at bit 8, before the zone cross byte. */
static void encode_zone(const State *s,unsigned z,uint8_t *p)
{
    zero(p,ZONE);p[3]=z?0:255;
    if(!z)copy(p+4,s->record,DR);
    unsigned at=z?4:64,link=1,end=stop(s,z);
    for(unsigned b=base(z);b<end;){
        unsigned id=s->owner[b],next=b+1;
        while(next<end&&s->owner[next]==id)next++;
        if(!id){
            /* When a free run is exactly one group the terminator is
             * bit 15 of this word, immediately above the link field. */
            p16(p+link,(le16(p+link)&0x8000u)|((at-link)*8));
            link=at;
        }
        else p16(p+at,id);
        at+=(next-b)*2;p[at-1]|=128;b=next;
    }
    p[0]=checkzone(p,ZONE);
}
static uint64_t zone_at(const State *s,unsigned copy_no,unsigned z)
{return (uint64_t)s->mid*UNIT+(copy_no*s->zones+z)*ZONE;}
static int write_map(const Volume *v,const State *from,const State *to,unsigned which)
{
    uint8_t raw[ZONE];
    for(unsigned z=0;z<to->zones;z++){
        unsigned b=base(z),n=stop(to,z)-b;
        if(from&&same(from->owner+b,to->owner+b,n))continue;
        encode_zone(to,z,raw);
        int rc=put_raw(v,zone_at(to,which,z),raw,ZONE);if(rc)return rc;
    }
    return 0;
}
static unsigned native_byte(char c){return c=='.'?'/':(uint8_t)c;}
static int compare_names(const File *a,const File *b)
{
    unsigned i=0;
    for(;i<a->len&&i<b->len;i++){
        unsigned l=lower(native_byte(a->name[i])),r=lower(native_byte(b->name[i]));
        if(l!=r)return l<r?-1:1;
    }
    return (int)a->len-(int)b->len;
}
static int legal(const char *p,unsigned n)
{
    if(!n||n>NAME_LIMIT||(n==1&&*p=='.')||(n==2&&same(p,"..",2)))return 0;
    for(unsigned i=0;i<n;i++){
        unsigned c=(uint8_t)p[i];
        if(c<33||c>126||c=='/'||c==92||c==':'||c=='#'||c=='*'||c=='$'||
           c=='%'||c=='&'||c=='@'||c=='^'||c=='|')return 0;
    }
    return 1;
}
static void directory(const State *s,uint8_t *p)
{
    unsigned order[FILES],count=0;
    for(unsigned i=0;i<FILES;i++)if(s->file[i].id){
        unsigned j=count++;
        while(j&&compare_names(s->file+order[j-1],s->file+i)>0){order[j]=order[j-1];j--;}
        order[j]=i;
    }
    zero(p,DIR);p[0]=s->seq;copy(p+4,"SBPr",4);p32(p+8,1);p32(p+12,DIR);
    p32(p+16,count);p32(p+24,s->root_id);p[28]='$';p[29]=13;
    unsigned heap=32+28*count,n=0;
    for(unsigned i=0;i<count;i++){
        const File *f=s->file+order[i];uint8_t *e=p+32+28*i;
        p32(e,f->load);p32(e+4,f->exec);p32(e+8,f->size);p32(e+12,f->id<<8);
        p32(e+16,f->attr);p32(e+20,f->len);p32(e+24,n);
        for(unsigned j=0;j<f->len;j++)p[heap+n+j]=(uint8_t)native_byte(f->name[j]);
        p[heap+n+f->len]=13;n+=(f->len+4)&~3u;
    }
    p32(p+20,n);copy(p+DIR-8,"oven",4);p[DIR-4]=s->seq;
    uint32_t c=0;
    for(unsigned i=0;i<heap+n;i+=4)c=rot(c)^le32(p+i);
    c=rot(c)^le32(p+DIR-8);c=rot(c)^s->seq;
    p[DIR-1]=fold(rot(rot(c)));
}
static int publish_root(const Volume *v,const State *s)
{
    uint8_t p[DIR];directory(s,p);
    return put_raw(v,(uint64_t)s->root*UNIT,p,DIR);
}
