/* Log unique observed mailbox and reply edges, without storing payloads. */
#ifndef HF685X_FLOWS_H
#define HF685X_FLOWS_H
#include <stdio.h>
static struct Flow { unsigned kind,code,service,type,id; } flows[2048];
static unsigned nflows;
static void observe(unsigned kind,unsigned code,unsigned service,unsigned type,unsigned id)
{
    for(unsigned i=0;i<nflows;i++) {
        struct Flow *f=flows+i;
        if(f->kind==kind && f->code==code && f->service==service &&
           f->type==type && f->id==id) return;
    }
    if(nflows>=sizeof flows/sizeof *flows) abort();
    flows[nflows++]=(struct Flow){kind,code,service,type,id};
}
static int save_flows(const char *path)
{
    if(!path) return 0;
    FILE *f=fopen(path,"w");
    if(!f) return 1;
    for(unsigned i=0;i<nflows;i++) {
        struct Flow *r=flows+i;
        fprintf(f,"%s\t%#x\t%s\t%u\t%#x\n",r->kind ? "event" : "command",
                r->code,r->service ? "SP" : "UART",r->type,r->id);
    }
    return fclose(f)!=0;
}
#endif
