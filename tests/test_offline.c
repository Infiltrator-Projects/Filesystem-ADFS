/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <infiltratr/filesystem_module_v2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <time.h>
typedef struct {int fd;uint32_t sector;uint64_t bytes;unsigned writes,fail_flush;} Media;
static int rd(void *ctx,uint64_t at,void *p,uint32_t n)
{
    Media *m=ctx;
    if(at%m->sector || n%m->sector || n>m->sector || at>m->bytes || n>m->bytes-at)return -1;
    return pread(m->fd,p,n,(off_t)at)==(ssize_t)n?0:-1;
}
static int wr(void *ctx,uint64_t at,const void *p,uint32_t n)
{
    Media *m=ctx;
    if(at%m->sector || n%m->sector || n>m->sector || at>m->bytes || n>m->bytes-at)return -1;
    ++m->writes;
    return pwrite(m->fd,p,n,(off_t)at)==(ssize_t)n?0:-1;
}
static int flush(void *ctx){
    Media *m=ctx;
    if(fsync(m->fd))return -1;
    return m->fail_flush&&!--m->fail_flush?-1:0;
}
static void *allocate(void *ctx,size_t n){(void)ctx;return malloc(n);}
static void release(void *ctx,void *p){(void)ctx;free(p);}
static int entropy(void *ctx,void *p,uint32_t n)
{(void)ctx;return getrandom(p,n,0)==(ssize_t)n?0:-1;}
static uint32_t word(const unsigned char *p)
{return p[0]+((uint32_t)p[1]<<8)+((uint32_t)p[2]<<16)+((uint32_t)p[3]<<24);}
static uint64_t clock_ns(clockid_t id)
{
    struct timespec ts;
    if(clock_gettime(id,&ts)!=0)return 0u;
    return (uint64_t)ts.tv_sec*1000000000ull+(uint64_t)ts.tv_nsec;
}
static uint64_t real_ns(void *ctx){(void)ctx;return clock_ns(CLOCK_REALTIME);}
static uint64_t mono_ns(void *ctx){(void)ctx;return clock_ns(CLOCK_MONOTONIC);}
static int cancelled(void *ctx){(void)ctx;return 0;}
#define CHECK(x) do {if(!(x)){fprintf(stderr,"ADFS format line %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(int argc,char **argv)
{
    if(argc!=4)return 2;
    void *lib=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if(!lib){fprintf(stderr,"%s\n",dlerror());return 2;}
    IfsFsModuleApiEntryV2 get=NULL;
    void *symbol=dlsym(lib,IFS_FS_COMMON_EXPORT_V2);
    if(!symbol || sizeof(get)!=sizeof(symbol))return 2;
    memcpy(&get,&symbol,sizeof(get));
    const IfsFsModuleApiV2 *api=get();
    if(!ifs_fs_api_v2_valid(api,"adfs"))return 2;
    const IfsFsCoreOpsV2 *core=(const void*)ifs_fs_group_v2(api,IFS_FS_GROUP_CORE);
    const IfsFsVolumeOpsV2 *vol=(const void*)ifs_fs_group_v2(api,IFS_FS_GROUP_VOLUME);
    if(!core || !vol || !vol->format)return 2;
    Media m={.sector=(uint32_t)strtoul(argv[3],NULL,10),.bytes=128ull*1024u*1024u};
    uint32_t variant=2;
    m.fd=open(argv[2],O_CREAT|O_EXCL|O_NOFOLLOW|O_RDWR,0600);
    if(m.fd<0)return 2;
    int result=1;
    CHECK(ftruncate(m.fd,(off_t)m.bytes)==0);
    IfsFsHostRuntimeV2 h={
        .abi_version=IFS_FS_HOST_ABI_V2,.structure_bytes=sizeof(h),
        .capabilities=IFS_FS_HOST_EXCLUSIVE|IFS_FS_HOST_DURABLE|
                      IFS_FS_HOST_CLOCK|IFS_FS_HOST_CANCEL,
        .volume_bytes=m.bytes,.logical_sector_bytes=m.sector,
        .physical_sector_bytes=m.sector,.maximum_transfer_bytes=m.sector,
        .context=&m,.read_at=rd,.write_at=wr,.flush=flush,
        .allocate=allocate,.release=release,.random_bytes=entropy,
        .monotonic_ns=mono_ns,.realtime_ns=real_ns,.cancelled=cancelled
    },ro=h;
    ro.capabilities=IFS_FS_HOST_READ_ONLY|IFS_FS_HOST_CLOCK|IFS_FS_HOST_CANCEL;
    ro.write_at=NULL;ro.flush=NULL;
    CHECK(ifs_fs_host_v2_valid(&h) && ifs_fs_host_v2_valid(&ro));
    const IfsFsDefragOpsV2 *d=(const void*)ifs_fs_group_v2(api,IFS_FS_GROUP_DEFRAG);
    CHECK(d && d->recover);
    CHECK(vol->format(&ro,variant,NULL,0)==IFS_FS_ACCESS);
    CHECK(vol->format(&h,3,NULL,0)==IFS_FS_UNSUPPORTED&&!m.writes);
    IfsFsVolumeInfoV2 info={.structure_bytes=sizeof(info)};
    static unsigned char expected[8388609],got[8388609];
    for(unsigned j=0;j<sizeof(expected);j++)expected[j]=(unsigned char)(j*7+(j>>12)+5);
    void *mount=NULL,*other=NULL;
    for(unsigned policy=0;policy<=10;policy+=10){
        unsigned repairs=0;
        for(unsigned fault=1;fault<=6;fault++){
            CHECK(!vol->format(&h,2,NULL,0));
            CHECK(!core->mount(&h,&mount,&info));
            CHECK(core->mount(&ro,&other,&info)==IFS_FS_BUSY&&!other);
            CHECK(vol->format(&h,2,NULL,0)==IFS_FS_BUSY);
            CHECK(!core->create(mount,"/FIRST",IFS_FS_ENTRY_FILE));
            CHECK(!core->rename(mount,"/FIRST","/PROOF"));
            CHECK(core->create(mount,"/PROOF",IFS_FS_ENTRY_FILE)==IFS_FS_EXISTS);
            CHECK(!core->create(mount,"/BLOCKER",IFS_FS_ENTRY_FILE));
            CHECK(!core->write(mount,"/PROOF",0,expected,4096));
            CHECK(!core->write(mount,"/BLOCKER",0,"KEEP",4));
            CHECK(!core->write(mount,"/PROOF",4096,expected+4096,sizeof(expected)-4096));
            IfsFsExtentV2 ext[2];uint32_t used=0;
            CHECK(!d->map(mount,"/PROOF",0,ext,2,&used)&&used==2);
            uint64_t count=0,moved=0;void *plan=NULL;
            CHECK(!d->plan(mount,"/",policy,&plan)&&plan);
            CHECK(core->write(mount,"/PROOF",0,"X",1)==IFS_FS_BUSY);
            CHECK(d->verify(mount,plan)==IFS_FS_BUSY);
            if(fault<=5){
                m.fail_flush=fault;
                CHECK(d->execute(mount,plan,&moved)==IFS_FS_IO_ERROR&&!m.fail_flush);
            }else{
                CHECK(!d->execute(mount,plan,&moved)&&moved>=sizeof(expected));
                CHECK(!d->verify(mount,plan));
                CHECK(!d->map(mount,"/PROOF",0,ext,2,&used)&&used==1);
            }
            d->release_plan(mount,plan);
            CHECK(d->verify(mount,plan)==IFS_FS_INVALID);
            CHECK(!core->unmount(mount));
            CHECK(!core->mount(&h,&mount,&info));
            int recovery=d->recover(mount,0,&count);
            if(recovery)fprintf(stderr,"policy=%u flush=%u rc=%d\n",policy,fault,recovery);
            CHECK(!recovery);
            if(fault>=2&&fault<=4)CHECK(count==1);
            if(fault==1||fault>=5)CHECK(count==0);
            repairs+=(unsigned)count;
            CHECK(!d->recover(mount,0,&count)&&!count);
            CHECK(!vol->check(mount,0,&count)&&!count);
            CHECK(!core->unmount(mount));
            CHECK(!core->mount(&ro,&mount,&info));
            CHECK(core->mount(&h,&other,&info)==IFS_FS_BUSY&&!other);
            CHECK(core->write(mount,"/PROOF",0,"X",1)==IFS_FS_ACCESS);
            CHECK(!core->read(mount,"/PROOF",0,got,sizeof(got))&&!memcmp(got,expected,sizeof(got)));
            CHECK(!core->read(mount,"/BLOCKER",0,got,4)&&!memcmp(got,"KEEP",4));
            CHECK(!core->unmount(mount));
        }
        CHECK(repairs>0);
        printf("ADFS policy %u sector %u five interruptions and %u map repairs PASS\n",policy,m.sector,repairs);
    }
    CHECK(!core->mount(&h,&mount,&info));
    CHECK(!core->truncate(mount,"/PROOF",511));
    CHECK(!core->truncate(mount,"/PROOF",65537));
    CHECK(!core->read(mount,"/PROOF",0,got,65537)&&!memcmp(got,expected,511));
    for(unsigned i=511;i<65537;i++)CHECK(got[i]==0);
    CHECK(!core->remove(mount,"/PROOF"));
    CHECK(!core->unmount(mount));
    CHECK(!core->mount(&h,&mount,&info));
    CHECK(core->read(mount,"/PROOF",0,got,1)==IFS_FS_NOT_FOUND);
    CHECK(!core->read(mount,"/BLOCKER",0,got,4)&&!memcmp(got,"KEEP",4));
    CHECK(!core->create(mount,"/REUSED",IFS_FS_ENTRY_FILE));
    CHECK(!core->unmount(mount));
    for(unsigned i=1;i<=5;i++){
        CHECK(!core->mount(&h,&mount,&info));
        m.fail_flush=i;
        CHECK(core->rename(mount,"/BLOCKER","/SECOND")==IFS_FS_IO_ERROR&&!m.fail_flush);
        CHECK(!core->unmount(mount));
        CHECK(!core->mount(&h,&mount,&info));
        uint64_t count=0;
        CHECK(!d->recover(mount,0,&count));
        CHECK(!core->read(mount,i<=3?"/BLOCKER":"/SECOND",0,got,4)&&!memcmp(got,"KEEP",4));
        if(i>=4)CHECK(!core->rename(mount,"/SECOND","/BLOCKER"));
        CHECK(!core->unmount(mount));
    }
    /* Validate the two native map copies independently of driver state. */
    unsigned char boot[512],byte,primary[1024],mirror[1024];
    CHECK(pread(m.fd,boot,sizeof boot,3072)==512);
    unsigned zones=boot[457]+((unsigned)boot[490]<<8);
    CHECK(word(boot+464)==m.bytes&&zones>=3);
    off_t map=(off_t)((zones/2)*8160-480)*1024;
    off_t backup=map+(off_t)zones*1024;
    CHECK(pread(m.fd,primary,sizeof primary,map)==1024);
    CHECK(pread(m.fd,mirror,sizeof mirror,backup)==1024);
    CHECK(!memcmp(primary,mirror,sizeof primary));
    unsigned before=m.writes;
    byte=primary[0]^1;
    CHECK(pwrite(m.fd,&byte,1,map)==1);
    CHECK(core->mount(&h,&mount,&info)==IFS_FS_CORRUPT&&!mount&&m.writes==before);
    CHECK(pwrite(m.fd,primary,1,map)==1);
    CHECK(pwrite(m.fd,&byte,1,backup)==1);
    CHECK(!core->mount(&h,&mount,&info)&&m.writes==before);
    CHECK(core->write(mount,"/BLOCKER",0,"X",1)==IFS_FS_BUSY);
    uint64_t count=0;
    CHECK(vol->check(mount,0,&count)==IFS_FS_CORRUPT&&count==1);
    CHECK(!d->recover(mount,0,&count)&&count==1);
    CHECK(!core->unmount(mount));
    CHECK(pread(m.fd,mirror,sizeof mirror,backup)==1024&&!memcmp(primary,mirror,sizeof primary));
    result=0;
done:
    close(m.fd);
    dlclose(lib);
    return result;
}
