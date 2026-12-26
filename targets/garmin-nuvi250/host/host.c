/* SPDX-License-Identifier: MIT */
/* Runs a PocketJS application (src/lib.rs) as a program of the nüvi 250's firmware. The addresses are those of hardware ID 0660,
   firmware 5.10, and the program needs the patches `apps` and `display` of nuvi-kit. The menus wait while it runs, and there is no
   C library. app(seconds): 0 runs until the application asks for app.close. */
typedef unsigned char u8;
typedef unsigned short u16;

#define TICK()      (((unsigned (*)(void))0x10235139)())        /* milliseconds since the start */
#define SLEEP(ms)   (((void (*)(int))0x10235279)(ms))           /* gives the other tasks time */
#define BACK_BUFFER (*(u16 *volatile *)0x10932c60)              /* 320x240 pixels, RGB 5-6-5, not visible yet */
#define SHOW()      (((void (*)(void *))0x100df6f5)(BACK_BUFFER)) /* shows it; BACK_BUFFER is the other one from now on */
#define BACKLIGHT   ((int (*)(int))0x100df25b)                  /* 0 to 100, not stored */
#define BRIGHTNESS  (*(volatile int *)0x10932c58)               /* what BACKLIGHT set last */

struct date { u8 month, day; u16 year; };
#define LOCAL_DATE  ((int (*)(struct date *))0x1006d5ad)        /* this and the next: 0 if the clock chip is unreadable */
#define UTC_SECONDS ((int (*)(unsigned *))0x1017cbad)           /* since 1989-12-31 */
#define TO_LOCAL(s) (((void (*)(unsigned *, unsigned *, int, int))0x1017c2b9)(s, s, 0x28, 1))

#define GPS_STATE     (*(volatile u16 *)0x1092feba)             /* 3 and higher: position known */
#define GPS_SPEED     ((int (*)(float *))0x100d488f)            /* meters per second, 0 without a position */
#define GPS_SATELLITE ((volatile u8 *)0x109301b4)               /* 12 of 20 bytes: number or 0xff, ..., strength as a float at 12 */

/* The `display` patch keeps the touches for the program that owns the screen. Ownership ends 3 s after `last`. */
struct touch { u16 state, x, y; };                              /* 0 down, 1 move, 2 and 3 up, 4 still down */
struct owner { unsigned magic, last, in, out; struct touch touch[8]; };
#define OWNER       ((volatile struct owner *)0x11e82000)
#define OWNED       0x4e524353
#define TOUCH_READY (*(volatile u8 *)0x10836401)                /* the panel reports one movement, then waits for a 1 here */

#define TOP   0x11950000u                                       /* end of the memory for programs */
#define STACK 0x20000u                                          /* the layout needs more than the task of the menus has */

/* The order of `fields` in ../index.ts. */
enum { YEAR, MONTH, DAY, HOUR, MINUTE, SECOND, UPTIME, FIX, SPEED, SATELLITES, LEVEL, FIELDS };
struct device { int values[FIELDS]; int down, x, y; };
struct wish { int show, close, backlight; };
extern void nuvi_start(u8 *heap, unsigned size);
extern void nuvi_frame(const struct device *, u16 *screen, struct wish *);
extern u8 _bss[], _end[];

unsigned menu_stack;
int seconds, result;
unsigned stats[4];                                              /* frames, drawn, ms for drawn frames, ms for all frames */

/* enter() runs run() on the stack that ends at sp. leave() ends it from any depth. */
__asm__(".text\n.arm\n.type enter, %function\nenter: push {r4-r11, lr}\n ldr r1, =menu_stack\n str sp, [r1]\n mov sp, r0\n bl run\n"
        ".type leave, %function\nleave: ldr r1, =menu_stack\n ldr sp, [r1]\n pop {r4-r11, lr}\n bx lr\n.ltorg\n.thumb\n");
void enter(unsigned sp);
void leave(void) __attribute__((noreturn));

void nuvi_fail(unsigned line) {
    result = -(int)line;
    leave();
}

static void own_screen(void) {
    if (OWNER->magic != OWNED)
        OWNER->in = OWNER->out = 0;
    OWNER->last = TICK();
    OWNER->magic = OWNED;
}

static void look(struct device *d) {
    int *v = d->values;
    struct date now;
    unsigned time;
    float speed = 0;
    if (UTC_SECONDS(&time) && LOCAL_DATE(&now)) {
        TO_LOCAL(&time);
        v[HOUR] = time / 3600 % 24, v[MINUTE] = time / 60 % 60, v[SECOND] = time % 60;
        v[DAY] = now.day, v[MONTH] = now.month, v[YEAR] = now.year;
    }
    v[UPTIME] = TICK() / 1000;
    v[FIX] = GPS_STATE >= 3;
    GPS_SPEED(&speed);
    v[SPEED] = (int)(speed * 3.6f + 0.5f);                      /* km/h */
    v[SATELLITES] = 0;
    for (int i = 0; i < 12 * 20; i += 20)
        v[SATELLITES] += GPS_SATELLITE[i] != 0xff && *(volatile int *)(GPS_SATELLITE + i + 12) > 0;
    v[LEVEL] = BRIGHTNESS;
    TOUCH_READY = 1;
    if (OWNER->out != OWNER->in) {                              /* one per frame, so that a quick tap is not lost */
        volatile struct touch *t = &OWNER->touch[OWNER->out & 7];
        d->down = t->state != 2 && t->state != 3, d->x = t->x, d->y = t->y;
        OWNER->out++;
    }
}

__attribute__((used)) void run(void) {
    static struct device device;
    static struct wish wish;
    unsigned start = TICK();
    u8 *heap = (u8 *)(((unsigned)_end + 63) & ~63u);
    own_screen();
    nuvi_start(heap, TOP - STACK - (unsigned)heap);
    while (!wish.close && (!seconds || TICK() - start < seconds * 1000u)) {
        unsigned from = TICK();
        own_screen();
        look(&device);
        nuvi_frame(&device, BACK_BUFFER, &wish);
        if (wish.backlight >= 0)
            BACKLIGHT(wish.backlight);
        if (wish.show)
            SHOW();
        unsigned ms = TICK() - from;
        stats[0]++, stats[3] += ms;
        if (wish.show)
            stats[1]++, stats[2] += ms;
        SLEEP(ms < 32 ? 33 - ms : 1);
    }
}

__attribute__((section(".start"))) int app(int a, int b, int c, int d) {
    for (u8 *p = _bss; p < _end; p++)
        *p = 0;
    seconds = a;
    enter(TOP - 64);
    OWNER->magic = 0;
    return result;
}
