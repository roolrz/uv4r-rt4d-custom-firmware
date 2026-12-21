#include "resume.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t nor[RESUME_END-RESUME_BASE];
static unsigned writes, erases, cut = RESUME_BYTES;
static bool fail_erase;

static bool read_bytes(uint32_t address, uint8_t *out, size_t size)
{
    assert(address >= RESUME_BASE && address+size <= RESUME_END);
    memcpy(out,nor+(address-RESUME_BASE),size);
    return true;
}

static bool program(uint32_t address, const uint8_t *data, size_t size)
{
    assert(address >= RESUME_BASE && address+size <= RESUME_END);
    assert(size==RESUME_BYTES && address%RESUME_BYTES==0);
    uint8_t *p = nor+(address-RESUME_BASE);
    for (unsigned i=0; i<size; ++i) assert(p[i]==0xff);
    ++writes;
    memcpy(p,data,cut);
    return cut==size;
}

static bool erase(uint32_t address)
{
    assert(address==RESUME_BASE || address==RESUME_BASE+NOR_SECTOR_SIZE);
    ++erases;
    if (fail_erase) return false;
    memset(nor+(address-RESUME_BASE),0xff,NOR_SECTOR_SIZE);
    return true;
}

int main(void)
{
    ResumeIo io = {read_bytes,program,erase};
    ResumeLog log;
    Selection a = {.slot={0,1023},.zone={ALL_CHANNELS,249},.active=1};
    Selection b = {.slot={UINT16_MAX,7},.zone={ALL_CHANNELS,0},.vfo={true,false}};
    memset(nor,0xff,sizeof nor);
    assert(!resume_open(&log,io) && log.writable);
    assert(resume_save(&log,&a) && resume_save(&log,&a) && writes==1);
    assert(resume_open(&log,io) && selection_equal(&log.saved,&a));
    for (cut=0; cut<RESUME_BYTES; ++cut) {
        memset(nor+RESUME_BYTES,0xff,RESUME_BYTES);
        assert(resume_open(&log,io));
        assert(!resume_save(&log,&b));
        assert(resume_open(&log,io) && log.writable && selection_equal(&log.saved,&a));
    }
    assert(resume_save(&log,&b));
    assert(resume_open(&log,io) && selection_equal(&log.saved,&b));
    nor[2*RESUME_BYTES+9]^=1;
    assert(resume_open(&log,io) && selection_equal(&log.saved,&a));
    memset(nor,0xff,sizeof nor);
    nor[100]=0;
    assert(!resume_open(&log,io) && !log.writable && !resume_save(&log,&a));
    assert(nor[100]==0 && !erases);
    memset(nor,0xff,sizeof nor);
    assert(!resume_open(&log,io));
    for (unsigned i=0; i<sizeof nor/RESUME_BYTES; ++i)
        assert(resume_save(&log,i%2 ? &b : &a));
    assert(!erases && log.bank==1);
    fail_erase=true;
    assert(!resume_save(&log,&a));
    assert(resume_open(&log,io) && selection_equal(&log.saved,&b));
    fail_erase=false;
    cut=9;
    assert(!resume_save(&log,&a));
    assert(resume_open(&log,io) && selection_equal(&log.saved,&b));
    cut=RESUME_BYTES;
    assert(resume_save(&log,&a));
    assert(resume_open(&log,io) && log.bank==0 && selection_equal(&log.saved,&a));
    assert(log.saved.lang == 0);
    Selection en = a;
    en.lang = 2;
    assert(!selection_equal(&en, &a));
    assert(resume_save(&log, &en));
    assert(resume_open(&log, io) && selection_equal(&log.saved, &en) && log.saved.lang == 2);
    Selection zh = en;
    zh.lang = 1;
    assert(resume_save(&log, &zh));
    assert(resume_open(&log, io) && selection_equal(&log.saved, &zh) && log.saved.lang == 1);
    Selection bad_lang = zh;
    bad_lang.lang = RESUME_LANG_MAX + 1u;
    assert(!resume_save(&log, &bad_lang));
    b.zone[1]=250;
    assert(!resume_save(&log,&b));
    puts("A/B resume, language pref, torn writes, CRC rollback, sector rotation and foreign data protection OK");
}
