/* Differential KV40 fixture. Storage is local RAM, never a flash device. */
#include <stdint.h>
typedef uint32_t U;
#define AT(t,a) (*(volatile t *)(a))
#define CHECK(x) do { if (!(x)) { print("FAIL " #x "\n"); for (;;) {} } } while (0)
#define BASE 0x20000u
#define NONE 0xffffffffu
static void print(const char *s) { while (*s) AT(U,0x101f1000)=*s++; }
static uint8_t disk[4224] __attribute__((aligned(4)));
static U digest=2166136261u,marks,large,locks,lookup,logged;
static void record(U value) { digest=(digest^value)*16777619u; }
static void clear(void *ptr,U size) { for(U i=0;i<size;i++) ((uint8_t *)ptr)[i]=0; }
static U checksum(const uint8_t *p,U n)
{
    U crc=NONE;
    while (n--) {
        crc^=*p++;
        for (int i=0;i<8;i++) crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
    }
    return ~crc;
}
int read_mock(U addr,uint8_t *dst,U n)
{
    CHECK(addr>=BASE && n<=sizeof disk && addr-BASE<=sizeof disk-n);
    for (U i=0;i<n;i++) dst[i]=disk[addr-BASE+i];
    record(addr); record(n);
    return 0;
}
int physical_mock(uint8_t *dst,U n,U addr)
{
    return read_mock(addr,dst,n);
}
void mark_mock(U addr,void *header,U count,U state)
{
    CHECK(addr==BASE && header && count==6 && state==5);
    marks++;
}
void large_mock(U a,U *entry,U flag)
{
    CHECK(!a && entry[12]==BASE && flag==1);
    large++;
}
void lock_mock(void) { CHECK(!locks); locks++; }
void unlock_mock(void) { CHECK(locks==1); locks--; }
void log_mock(U s) { CHECK(s==0x15a675); logged++; }
int lookup_mock(U name,U *entry)
{
    CHECK(locks==1 && name==0xd2417);
    entry[3]=96;
    entry[13]=BASE;
    return lookup;
}
static void settings(void)
{
    unsigned (*get)(U,void *,U,U *)=(void *)0x9d794;
    uint8_t dst[130];
    U actual=123;
    AT(uint8_t,0x4209fe)=0;
    CHECK(get(0xd2417,dst,96,&actual)==0 && logged==1 && actual==123);
    AT(uint8_t,0x4209fe)=1;
    for (lookup=0;lookup<=1;lookup++) for (U i=0;i<129;i++) {
        U n=!lookup ? 0 : i<96 ? i : 96;
        clear(dst,sizeof dst);
        CHECK(get(0xd2417,dst,i,&actual)==n && actual==96*lookup && !locks);
        CHECK(get(0xd2417,0,i,0)==n && !locks);
        for (U j=0;j<sizeof dst;j++) CHECK(dst[j]==(j<n ? disk[j] : 0));
    }
}
static void records(void)
{
    U (*parse)(U *)=(void *)0x9caa8;
    U (*state)(uint8_t *,U)=(void *)0x9c2ec;
    U (*crc)(U,const void *,U)=(void *)0x9dbf8;
    AT(U,0x400414)=65536;
    for (U i=0;i<sizeof disk;i++) disk[i]=i*13+7;
    for (U i=0;i<256;i++) {
        disk[0]=i;
        U n=5;
        while (n && (i&(256u>>n))) n--;
        CHECK(state(disk,6)==n);
        CHECK(crc(0,disk,i)==checksum(disk,i));
    }
    for (U i=0;i<386;i++) {
        U e[14]; clear(e,sizeof e);
        e[12]=BASE;
        U length=24+i;
        disk[0]=255;
        AT(U,disk+4)=0x3034564b;
        AT(U,disk+8)=length;
        disk[16]=i%33;
        AT(U,disk+20)=i-disk[16];
        AT(U,disk+12)=checksum(disk+16,length-16);
        CHECK(parse(e)==0 && ((uint8_t *)e)[1]==1);
        CHECK(e[2]==length && e[3]==i-disk[16] && e[13]==BASE+24+disk[16]);
        for (U j=0;j<disk[16];j++) CHECK(((uint8_t *)e)[16+j]==disk[24+j]);
        disk[length-1]^=1;
        CHECK(parse(e)==2 && ((uint8_t *)e)[1]==0);
    }
    U e[14]; clear(e,sizeof e); e[12]=BASE;
    for (U i=0;i<16;i++) {
        AT(U,disk+8)=i;
        CHECK(parse(e)==2 && e[2]==24 && ((uint8_t *)e)[0]==5);
    }
    AT(U,disk+8)=NONE;
    CHECK(parse(e)==2 && marks==17);
    AT(U,disk+8)=4081;
    CHECK(parse(e)==2 && large==1);
}
static void scan(void)
{
    U (*next)(U *,U *)=(void *)0x9c614;
    U sector[2]={0,BASE},e[14]; clear(e,sizeof e);
    e[12]=NONE;
    CHECK(next(sector,e)==BASE+16);
    e[12]=BASE+16;
    e[2]=32;
    for (U i=0;i<2;i++) {
        ((uint8_t *)e)[1]=i;
        U start=i ? 48 : 17;
        for (U j=0;j<256;j++) {
            clear(disk,sizeof disk);
            U magic=start+j+4;
            disk[magic]='K'; disk[magic+1]='V'; disk[magic+2]='4'; disk[magic+3]='0';
            CHECK(next(sector,e)==BASE+start+j);
        }
    }
    clear(disk,sizeof disk);
    CHECK(next(sector,e)==NONE);
    AT(U,0x420a18)=BASE;
    AT(U,0x420a1c)=BASE+48;
    CHECK(next(sector,e)==NONE);
}
static void cache(void)
{
    void (*update)(const void *,U,U)=(void *)0x9c41c;
    for (U i=0;i<16;i++) {
        AT(U,0x420978+8*i)=i<<16;
        AT(U,0x42097c+8*i)=NONE;
    }
    for (U i=0;i<1024;i++) {
        U key=(i*71)%23;
        update(&key,4,i%7 ? BASE+i : NONE);
        for (U j=0;j<32;j++) record(AT(U,0x420978+4*j));
    }
}
/* Exercise the original lookup and sector traversal, with only storage
 * and locks intercepted. */
static void chain(void)
{
    unsigned (*get)(const char *,void *,U,U *)=(void *)0x9d794;
    unsigned (*sector)(U,U *,U)=(void *)0x9cc1c;
    U s[6], actual;
    static const char key[]="testkey";
    uint8_t result[128];
    AT(U,0x4209f8)=BASE;
    AT(U,0x400414)=4096;
    AT(uint8_t,0x4209fe)=1;
    for (U len=1;len<=96;len++) {
        for (U i=0;i<sizeof disk;i++) disk[i]=255;
        for (U i=0;i<4;i++) AT(U,0x420a18+8*i)=NONE;
        for (U i=0;i<32;i++) AT(U,0x420978+4*i)=NONE;
        U size=24+7+len;
        disk[0]=0x3f;
        AT(U,disk+4)=0x30344645;
        disk[16]=0x3f;
        AT(U,disk+20)=0x3034564b;
        AT(U,disk+24)=size;
        disk[32]=7;
        AT(U,disk+36)=len;
        for (U i=0;i<7;i++) disk[40+i]=key[i];
        for (U i=0;i<len;i++) disk[47+i]=i^len;
        AT(U,disk+28)=checksum(disk+32,size-16);
        CHECK(sector(BASE,s,1)==0 && s[5]==BASE+16+size && s[4]==4080-size);
        CHECK(sector(BASE,s,1)==0 && s[5]==BASE+16+size && s[4]==4080-size);
        for (U pass=0;pass<3;pass++) {
            U limit=pass==0 ? 0 : pass==1 ? len/2 : len;
            CHECK(get(key,result,limit,&actual)==limit && actual==len && !locks);
            for (U i=0;i<limit;i++) CHECK(result[i]==(i^len));
        }
        CHECK(get("missing",result,32,&actual)==0 && actual==0);
        CHECK(AT(U,0x42097c)==BASE+16);
        CHECK(AT(uint16_t,0x42097a)==32);
    }
    print("96 EF40/KV40 sector, cold/hot lookup and missing key cases OK\n");
}

void test(void)
{
    if (AT(U,0x9c870)>>24==0xea) {
        records(); settings(); scan(); cache();
    } else {
        chain();
    }
    print("KV40 flags, CRC, record reads, scan and cache OK ");
    for (int i=28;i>=0;i-=4) AT(U,0x101f1000)="0123456789abcdef"[(digest>>i)&15];
    print("\ndone\n");
    for (;;) {}
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n b test\n");
