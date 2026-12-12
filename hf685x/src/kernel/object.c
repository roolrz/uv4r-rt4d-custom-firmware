#include "kernel.h"

#define OBJECT_CLASS_TABLE     0x411360

Class *class_lookup(unsigned type)
{
    Class *classes = (Class *)OBJECT_CLASS_TABLE;
    for (int i = 0; i < 10; i++)
        if (classes[i].type == type)
            return &classes[i];
    return NULL;
}

void unlink_node(Link *n)
{
    n->next->prev = n->prev;
    n->prev->next = n->next;
    reset_link(n);
}

void hook(Callback fn, void *arg)
{
    if (fn)
        fn(arg);
}

static void attach(Object *obj, Class *kind, const char *name)
{
    copy_name(obj->name, name, sizeof obj->name);
    hook(OBJECT_ATTACH_HOOK, obj);
    uint32_t key = irq_save();
    insert_after(&kind->objects, &obj->objects);
    irq_restore(key);
}

void object_init(Object *obj, unsigned type, const char *name)
{
    obj->type = type | STATIC_OBJECT;
    attach(obj, class_lookup(type), name);
}

void object_detach(Object *obj)
{
    hook(OBJECT_DETACH_HOOK, obj);
    uint32_t key = irq_save();
    unlink_node(&obj->objects);
    irq_restore(key);
}

Object *object_new(unsigned type, const char *name)
{
    Class *kind = class_lookup(type);
    Object *obj = allocate(kind->size);
    if (obj) {
        obj->type = type;
        obj->flags = 0;
        attach(obj, kind, name);
    }
    return obj;
}

void object_delete(Object *obj)
{
    object_detach(obj);
    release(obj);
}

unsigned is_static(Object *obj) { return obj->type >> 7; }
