/* Use the very same scenarios and effect comparator against actual ARM code.
 * Only service calls outside the controller are redirected in QEMU RAM. */
static unsigned heap_next;
U arm_alloc(U n)
{
    CHECK(n<=2048 && heap_next<0x580000);
    heap_next+=2048;
    return heap_next-2048;
}
U arm_free(U p)
{
    if (p==INPUT) { cpu.pc=RELEASE_PACKET; cpu.r[0]=p; compare(); }
    else CHECK(p>=HEAP && p<heap_next);
    return 0;
}
U arm_quiet(void) { return 0; }
U arm_channel(void) { return CHANNEL; }
U arm_contact(U id) { CHECK(id==44); return device.contact_index; }
U arm_dest(U index) { return index ? device.contact_id : device.default_id; }
U arm_kind(void) { return device.contact_kind; }
U arm_valid(void) { return device.contact_valid; }
U arm_self(void) { return device.self_id; }
U arm_query(U channel,U selector)
{
    CHECK(channel==CHANNEL);
    if (kind && kind!=0x110c) {
        cpu.pc=0x72c90;
        cpu.r[0]=channel;
        cpu.r[1]=selector;
        compare();
        return cpu.r[0];
    }
    switch (selector) {
    case 0: return device.channel_id;
    case 1: return device.mode;
    case 2: return device.allow_call;
    case 6: return device.power;
    case 17: return 44;
    case 37: return device.call_option;
    default: CHECK(0);
    }
}
#define OBSERVE(name,addr) U name(U a,U b,U c,U d,U extra) { \
    cpu.pc=addr; cpu.r[0]=a; cpu.r[1]=b; cpu.r[2]=c; cpu.r[3]=d; \
    cpu.r[13]=(uintptr_t)&extra; compare(); return cpu.r[0]; }
OBSERVE(arm_tx,0x4d320)
OBSERVE(arm_post,0x7eb60)
OBSERVE(arm_create,CREATE_TIMER)
OBSERVE(arm_start,START_TIMER)
OBSERVE(arm_stop,STOP_TIMER)
OBSERVE(arm_wake,0x57d74)
OBSERVE(arm_delay,0x9e4dc)
OBSERVE(arm_yield,0xa1834)
OBSERVE(arm_clear,0x48438)

static void run(U pc,unsigned size)
{
    heap_next=HEAP;
    ((void (*)(U,U,U))pc)(kind,INPUT,size);
    CHECK(seen==count);
}
__asm__(".global _start\n_start:\n ldr sp, =0x780000\n bl main\n b .\n");
