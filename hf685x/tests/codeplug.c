#include "machine.h"
#include "codeplug.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BASE=0x42591e, END=0x8000, STACK=0x600000 };
static uint8_t ram[0x700000];
static Cpu cpu={.memory=ram,.size=sizeof ram,.cpsr=0xd3};
static unsigned cases;
#define CHECK(x) do { if(!(x)) {fprintf(stderr,"case %u pc %x line %d %s\n",cases,cpu.pc,__LINE__,#x); exit(1);} } while(0)
static ConfigBlock block;
static U query(U entry,U a,U b)
{
    cpu.r[0]=a; cpu.r[1]=b; cpu.r[13]=STACK; cpu.r[14]=END;
    cpu.pc=entry;
    for(U n=0;cpu.pc!=END;n++) {
        CHECK(n<100000 && !cpu.stop);
        if(cpu.pc==0x841cc) {
            CHECK(cpu.r[0]==block.key && cpu.r[1]==block.length);
            CHECK(cpu.r[2]==BASE+block.offset && cpu.r[3]==block.flag);
            cpu.pc=cpu.r[14];
        } else if(cpu.pc==0xae76c && cpu.r[0]==0x42dbd4) {
            CHECK(!cpu.r[1] && cpu.r[2]==256);
            memset(ram+cpu.r[0],0,256);
            cpu.pc=cpu.r[14];
        } else if(cpu.pc==0xae76c) {
            CHECK(cpu.r[0]==STACK-216 && !cpu.r[1] && cpu.r[2]==200);
            memset(ram+cpu.r[0],0,200);
            cpu.pc=cpu.r[14];
        } else execute_one(&cpu);
    }
    CHECK(cpu.r[13]==STACK);
    cases++;
    return cpu.r[0];
}
int main(void)
{
    load_constants(&cpu);
    memcpy(ram+0x400020,ram+0x15bbf8,72656);
    Codeplug b={ram+BASE,CONFIG_SIZE,ram+0x4003a8,ram+0x400208};
    Controller c={0};
    for(unsigned t=0;t<16;t++) {
        for(unsigned i=0;i<CONFIG_SIZE;i++) ram[BASE+i]=(i*31+t*79)^(i>>4);
        for(unsigned i=0;i<200;i++) ram[BASE+CONTACT_BASE+i*22]=i%5<t%6;
        for(unsigned i=1;i<=255;i++) CHECK(contact_index(&b,i)==query(0x66b78,i,0));
        CHECK(contact_index(&b,0)==255);
        for(unsigned i=0;i<=256;i++) {
            if (i<256) {
                uint8_t *p=ram+BASE+CHANNEL_BASE+i*67;
                p[27]=t%4; p[29]=t/4; p[28]=i; p[30]=255-i;
                p[2]=i%7; p[5]=i%2; p[38]=i;
                CHECK(load_channel(&c,&b,i));
                CHECK(c.self_id==query(0x57d4c,0,0));
                CHECK(c.default_id==query(0x57fa0,0,0));
                CHECK(p[25]==query(0x57da4,i,0));
                if(c.contact_index!=255) {
                    CHECK(c.contact_id==query(0x57fa0,c.contact_index,0));
                    CHECK(c.contact_kind==query(0x57fd0,c.contact_index,0));
                    CHECK(c.contact_valid==query(0x57fe8,c.contact_index,0));
                }
            }
            for(unsigned field=0;field<48;field++)
                CHECK(channel_query(&b,i,field)==query(0x72c90,i,field));
        }
        ram[0x42ea99]=t&1; ram[0x41b901]=t&2;
        write_mem(&cpu,0x4257e4,6,2);
        write_mem(&cpu,0x4013da,9,2);
        write_mem(&cpu,0x42ea66,128,2);
        CHECK(selected_channel(t&1,t&2,6,9,128)==query(0x5e850,0,0));
    }
    static uint8_t copy[CONFIG_SIZE];
    memcpy(copy,ram+BASE,CONFIG_SIZE);
    for(unsigned i=0;i<256;i++) {
        for(unsigned field=0;field<44;field++) {
            U data=i<3 ? i : 0x8456a700+i;
            CHECK(edit_channel(copy,sizeof copy,i,field,data,&block));
            cpu.r[2]=data;
            query(0x73168,i,field);
            CHECK(!memcmp(copy,ram+BASE,CONFIG_SIZE));
        }
    }
    memset(ram+BASE,0,CONFIG_SIZE);
    for(unsigned i=0;i<200;i++) {
        unsigned p=BASE+CONTACT_BASE+i*22;
        ram[p]=i+1; ram[p+1]=i%3;
        write_mem(&cpu,p+18,123456+i,4);
    }
    for(unsigned i=0;i<256;i++) {
        unsigned p=BASE+CHANNEL_BASE+i*67;
        write_mem(&cpu,0x4257e4,i,2);
        ram[p+37]=i%5;
        unsigned group=BASE+6064+34*(i%5 ? i%5-1 : 0);
        ram[group]=i%7; ram[group+1]=i%6;
        for(unsigned j=0;j<16;j++) ram[group+18+j]=j<14 ? i+j : 3;
        memset(ram+0x42dbd4,0xaa,256);
        U ids[64],count;
        memset(ids,0xaa,256);
        CHECK(receive_group(&b,i,ids,&count));
        query(0x734e0,0,0);
        CHECK(count==ram[0x4257ea] && !memcmp(ids,ram+0x42dbd4,256));
        unsigned lo=0x42e1b3+1112,hi=0x42dcfe + 1112;
        for(unsigned j=0;j<130;j++) { ram[lo+j]=j+i; ram[hi+j]=i-j; }
        ram[lo]=i%33; ram[hi]=(255-i)%33;
        write_mem(&cpu,p+20,299999999+i%2,4);
        memset(ids,0xaa,256);
        memset(ram+0x500000,0xaa,256);
        int n=select_band_list(&b,i,(BandList){ram+lo,130},(BandList){ram+hi,130},ids,64);
        CHECK(n>=0 && (U)n==query(0x73404,0x500000,0));
        CHECK(!memcmp(ids,ram+0x500000,256));
    }
    b.size--;
    CHECK(!load_channel(&c,&b,255) && channel_query(&b,255,0)==UINT32_MAX);
    printf("%u channel, tone, contact, group and edit operations matched translated ARM\n",cases);
}
