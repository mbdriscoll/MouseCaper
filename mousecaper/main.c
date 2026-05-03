#include <Quickdraw.h>
#include <Windows.h>
#include <Events.h>
#include <Fonts.h>
#include <Menus.h>
#include <Memory.h>
#include <ToolUtils.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define SCREEN_W 480
#define SCREEN_H 300

#define MAX_WALLS 32
#define MAX_PATH 256
#define MAX_CHEESE 16
#define MAX_CATS 6
#define MAX_PATROL 8

#define MOUSE_SPEED 3
#define MOUSE_RADIUS 6
#define CHEESE_RADIUS 4
#define EXIT_RADIUS 12

#define CAT_RADIUS 7
#define CAT_PATROL_SPEED 1
#define CAT_CHASE_SPEED 3

typedef struct { short x, y; } Pt2;

typedef enum {
    ST_AIMING,
    ST_FOLLOWING,
    ST_WON,
    ST_CAUGHT
} State;

typedef enum {
    CAT_PATROLLER,   /* no vision; catches on contact */
    CAT_WATCHER,     /* stationary or slow; vision cone is instant detection */
    CAT_CHASER       /* vision triggers chase; catches on contact during chase */
} CatType;

typedef struct {
    short alive;
    CatType type;

    Pt2 pos;
    Pt2 patrol[MAX_PATROL];
    short patrolN;
    short patrolCur;
    short forward;

    float fx, fy;             /* facing unit vector */
    short sightRange;         /* 0 = no vision */
    float halfAngle;          /* radians, for drawing */
    float cosHalfAngleSq;     /* precomputed for vision check */
    float cosHalfAngle;       /* precomputed for cone drawing */
    float sinHalfAngle;       /* precomputed for cone drawing */

    Rect chaseRegion;         /* CHASER only */
    short chasing;
    short chaseTimer;         /* frames left chasing after losing sight */
} Cat;

typedef struct {
    Rect walls[MAX_WALLS];
    short wallCount;

    Pt2 mousePos;
    State state;

    Pt2 path[MAX_PATH];
    short pathLen;
    short pathIdx;

    Pt2 cheese[MAX_CHEESE];
    short cheeseAlive[MAX_CHEESE];
    short cheeseCount;
    short cheeseRemaining;

    Pt2 exit;

    Cat cats[MAX_CATS];
    short catCount;

    Rect buttonRect;
} Game;

static WindowPtr gWin;
static BitMap gOffBits;
static GrafPort gOffPort;
static BitMap gBgBits;
static GrafPort gBgPort;
static Game gG;
static float gDt = 1.0f;
static unsigned long gLastTick = 0;

static short iabs(short v) { return v < 0 ? -v : v; }
static void renderBackground(void);
static short sqrShort(short v) { return v * v; }

static short randRange(short lo, short hi)
{
    if (hi <= lo) return lo;
    return lo + (short)(rand() % (hi - lo));
}

static short ptInsideWalls(Pt2 p, short margin)
{
    for (short i = 0; i < gG.wallCount; i++) {
        Rect r = gG.walls[i];
        if (p.x >= r.left - margin && p.x < r.right + margin &&
            p.y >= r.top  - margin && p.y < r.bottom + margin)
            return 1;
    }
    return 0;
}

static Pt2 resolveMove(Pt2 oldPos, Pt2 newPos, short radius)
{
    if (!ptInsideWalls(newPos, radius)) return newPos;
    Pt2 slideX; slideX.x = newPos.x; slideX.y = oldPos.y;
    if (!ptInsideWalls(slideX, radius)) return slideX;
    Pt2 slideY; slideY.x = oldPos.x; slideY.y = newPos.y;
    if (!ptInsideWalls(slideY, radius)) return slideY;
    return oldPos;
}

static void addWall(short l, short t, short r, short b)
{
    SetRect(&gG.walls[gG.wallCount++], l, t, r, b);
}

static void addCheese(short x, short y)
{
    gG.cheese[gG.cheeseCount].x = x;
    gG.cheese[gG.cheeseCount].y = y;
    gG.cheeseAlive[gG.cheeseCount] = 1;
    gG.cheeseCount++;
    gG.cheeseRemaining++;
}

static void setCatFacingFromTarget(Cat *c, Pt2 target)
{
    float dx = (float)(target.x - c->pos.x);
    float dy = (float)(target.y - c->pos.y);
    float d = sqrt(dx * dx + dy * dy);
    if (d < 0.5f) {
        c->fx = 1.0f; c->fy = 0.0f;
    } else {
        c->fx = dx / d;
        c->fy = dy / d;
    }
}

static Cat *addCat(CatType type, short x, short y, const Pt2 *pts, short n,
                   short sightRange, float halfAngleDeg)
{
    Cat *c = &gG.cats[gG.catCount++];
    c->alive = 1;
    c->type = type;
    c->pos.x = x;
    c->pos.y = y;
    c->patrolN = n;
    for (short i = 0; i < n; i++) c->patrol[i] = pts[i];
    c->patrolCur = 0;
    c->forward = 1;
    c->sightRange = sightRange;
    c->halfAngle = halfAngleDeg * (float)M_PI / 180.0f;
    float ch = cos(c->halfAngle);
    c->cosHalfAngleSq = ch * ch;
    c->cosHalfAngle = ch;
    c->sinHalfAngle = sin(c->halfAngle);
    c->chasing = 0;
    c->chaseTimer = 0;
    SetRect(&c->chaseRegion, 0, 0, SCREEN_W, SCREEN_H);
    if (n >= 1) setCatFacingFromTarget(c, pts[0]);
    return c;
}

static void randomLevel(void)
{
    Rect savedBtn = gG.buttonRect;
    memset(&gG, 0, sizeof(gG));
    gG.buttonRect = savedBtn;

    /* border walls */
    addWall(0, 0, SCREEN_W, 6);
    addWall(0, SCREEN_H - 6, SCREEN_W, SCREEN_H);
    addWall(0, 0, 6, SCREEN_H);
    addWall(SCREEN_W - 6, 0, SCREEN_W, SCREEN_H);

    /* 3-5 random inner walls */
    short numWalls = 3 + rand() % 3;
    for (short i = 0; i < numWalls && gG.wallCount < MAX_WALLS - 1; i++) {
        short horizontal = rand() % 2;
        short x = randRange(40, SCREEN_W - 140);
        short y = randRange(40, SCREEN_H - 80);
        short len = randRange(60, 160);
        if (horizontal) addWall(x, y, x + len, y + 12);
        else            addWall(x, y, x + 12, y + len);
    }

    /* 4-5 cheese */
    short cheeseTarget = 4 + rand() % 2;
    short cheeseTries = 0;
    while (gG.cheeseCount < cheeseTarget && cheeseTries < 100) {
        cheeseTries++;
        Pt2 p;
        p.x = randRange(20, SCREEN_W - 20);
        p.y = randRange(28, SCREEN_H - 30);
        if (ptInsideWalls(p, 8)) continue;
        short ok = 1;
        for (short j = 0; j < gG.cheeseCount; j++) {
            short dx = p.x - gG.cheese[j].x;
            short dy = p.y - gG.cheese[j].y;
            if (dx * dx + dy * dy < 50 * 50) { ok = 0; break; }
        }
        if (ok) addCheese(p.x, p.y);
    }

    /* exit on right side */
    {
        short tries = 0;
        do {
            gG.exit.x = randRange(SCREEN_W - 60, SCREEN_W - 20);
            gG.exit.y = randRange(40, SCREEN_H - 40);
            tries++;
        } while (ptInsideWalls(gG.exit, EXIT_RADIUS) && tries < 50);
    }

    /* mouse start in left third */
    {
        short tries = 0;
        do {
            gG.mousePos.x = randRange(15, 70);
            gG.mousePos.y = randRange(20, SCREEN_H - 30);
            tries++;
        } while (ptInsideWalls(gG.mousePos, MOUSE_RADIUS) && tries < 50);
    }

    /* 2-3 cats, mixed types */
    short numCats = 2 + rand() % 2;
    for (short i = 0; i < numCats; i++) {
        short placed = 0;
        for (short tries = 0; tries < 20 && !placed; tries++) {
            short rt = rand() % 3;
            CatType t = (rt == 0) ? CAT_PATROLLER :
                        (rt == 1) ? CAT_WATCHER : CAT_CHASER;
            short cx = randRange(100, SCREEN_W - 100);
            short cy = randRange(50, SCREEN_H - 60);
            short ddx = cx - gG.mousePos.x;
            short ddy = cy - gG.mousePos.y;
            if (ddx * ddx + ddy * ddy < 90 * 90) continue;
            Pt2 origin; origin.x = cx; origin.y = cy;
            if (ptInsideWalls(origin, CAT_RADIUS + 2)) continue;

            Pt2 patrol[4];
            short pn = 2 + rand() % 2;
            if (pn > 4) pn = 4;
            patrol[0].x = cx; patrol[0].y = cy;
            for (short j = 1; j < pn; j++) {
                short px = cx + randRange(-70, 70);
                short py = cy + randRange(-40, 40);
                if (px < 20) px = 20;
                if (px > SCREEN_W - 20) px = SCREEN_W - 20;
                if (py < 30) py = 30;
                if (py > SCREEN_H - 30) py = SCREEN_H - 30;
                patrol[j].x = px;
                patrol[j].y = py;
            }
            short sight = (t == CAT_PATROLLER) ? 0 : randRange(45, 75);
            short angle = randRange(22, 38);
            Cat *cat = addCat(t, cx, cy, patrol, pn, sight, (float)angle);
            if (t == CAT_CHASER) {
                short rx = cx - 80, ry = cy - 60;
                short rr = cx + 120, rb = cy + 100;
                if (rx < 6) rx = 6;
                if (ry < 6) ry = 6;
                if (rr > SCREEN_W - 6) rr = SCREEN_W - 6;
                if (rb > SCREEN_H - 6) rb = SCREEN_H - 6;
                SetRect(&cat->chaseRegion, rx, ry, rr, rb);
            }
            placed = 1;
        }
    }

    gG.state = ST_AIMING;
    renderBackground();
}

static void initBitmap(BitMap *bm, GrafPort *port)
{
    short rb = ((SCREEN_W + 15) >> 4) << 1;
    bm->baseAddr = NewPtr((long)rb * SCREEN_H);
    bm->rowBytes = rb;
    SetRect(&bm->bounds, 0, 0, SCREEN_W, SCREEN_H);
    OpenPort(port);
    SetPortBits(bm);
    PortSize(SCREEN_W, SCREEN_H);
    MovePortTo(0, 0);
    Rect r;
    SetRect(&r, 0, 0, SCREEN_W, SCREEN_H);
    RectRgn(port->visRgn, &r);
    ClipRect(&r);
    EraseRect(&r);
}

static void initOffscreen(void)
{
    initBitmap(&gOffBits, &gOffPort);
    initBitmap(&gBgBits, &gBgPort);
}

/* ---------- Vision ---------- */
static short canCatSeeMouse(const Cat *c)
{
    if (c->sightRange <= 0) return 0;
    float dx = (float)(gG.mousePos.x - c->pos.x);
    float dy = (float)(gG.mousePos.y - c->pos.y);
    float d2 = dx * dx + dy * dy;
    float r2 = (float)c->sightRange * (float)c->sightRange;
    if (d2 > r2) return 0;
    float dot = c->fx * dx + c->fy * dy;
    if (dot <= 0.0f) return 0;
    /* dot² > cos²(halfAngle) * d² → in cone (|f|=1) */
    return (dot * dot) > (c->cosHalfAngleSq * d2);
}

/* ---------- Drawing ---------- */
static void drawMouseChar(Pt2 p)
{
    Rect r;
    SetRect(&r, p.x - MOUSE_RADIUS, p.y - MOUSE_RADIUS,
                p.x + MOUSE_RADIUS, p.y + MOUSE_RADIUS);
    PaintOval(&r);
    MoveTo(p.x - 2, p.y);
    LineTo(p.x - MOUSE_RADIUS - 5, p.y + MOUSE_RADIUS - 1);
    Rect e1, e2;
    SetRect(&e1, p.x - 5, p.y - MOUSE_RADIUS - 3, p.x - 1, p.y - MOUSE_RADIUS);
    SetRect(&e2, p.x + 1, p.y - MOUSE_RADIUS - 3, p.x + 5, p.y - MOUSE_RADIUS);
    PaintOval(&e1);
    PaintOval(&e2);
}

static void drawCheese(void)
{
    for (short i = 0; i < gG.cheeseCount; i++) {
        if (!gG.cheeseAlive[i]) continue;
        Rect r;
        SetRect(&r,
            gG.cheese[i].x - CHEESE_RADIUS, gG.cheese[i].y - CHEESE_RADIUS,
            gG.cheese[i].x + CHEESE_RADIUS, gG.cheese[i].y + CHEESE_RADIUS);
        PaintOval(&r);
    }
}

static void drawExit(void)
{
    Rect r;
    SetRect(&r, gG.exit.x - EXIT_RADIUS, gG.exit.y - EXIT_RADIUS,
                gG.exit.x + EXIT_RADIUS, gG.exit.y + EXIT_RADIUS);
    PenSize(2, 2);
    FrameRect(&r);
    PenSize(1, 1);
    MoveTo(r.left + 3, r.top + 3);
    LineTo(r.right - 4, r.bottom - 4);
    MoveTo(r.right - 4, r.top + 3);
    LineTo(r.left + 3, r.bottom - 4);
}

static void drawCone(const Cat *c, Pattern *pat)
{
    if (c->sightRange <= 0) return;
    float r = (float)c->sightRange;
    float ch = c->cosHalfAngle, sh = c->sinHalfAngle;
    short x1 = c->pos.x + (short)(r * (c->fx * ch + c->fy * sh));
    short y1 = c->pos.y + (short)(r * (-c->fx * sh + c->fy * ch));
    short x2 = c->pos.x + (short)(r * (c->fx * ch - c->fy * sh));
    short y2 = c->pos.y + (short)(r * (c->fx * sh + c->fy * ch));
    PenPat(pat);
    MoveTo(c->pos.x, c->pos.y); LineTo(x1, y1);
    MoveTo(c->pos.x, c->pos.y); LineTo(x2, y2);
    PenPat(&qd.black);
}

static void drawCat(const Cat *c)
{
    Rect r;
    SetRect(&r, c->pos.x - CAT_RADIUS, c->pos.y - CAT_RADIUS,
                c->pos.x + CAT_RADIUS, c->pos.y + CAT_RADIUS);
    PaintOval(&r);
    /* pointy ears */
    MoveTo(c->pos.x - CAT_RADIUS + 1, c->pos.y - CAT_RADIUS + 1);
    Line(2, -5);
    Line(3, 5);
    MoveTo(c->pos.x + CAT_RADIUS - 1, c->pos.y - CAT_RADIUS + 1);
    Line(-2, -5);
    Line(-3, 5);
    /* tail curls up */
    MoveTo(c->pos.x, c->pos.y);
    Line(CAT_RADIUS + 4, -2);
    Line(2, -4);

    /* CHASER: outline its region */
    if (c->type == CAT_CHASER) {
        PenPat(&qd.ltGray);
        FrameRect(&c->chaseRegion);
        PenPat(&qd.black);
    }
}

static void drawCats(void)
{
    /* Cones first (under bodies), watchers solid-ish, chasers light */
    for (short i = 0; i < gG.catCount; i++) {
        Cat *c = &gG.cats[i];
        if (!c->alive) continue;
        if (c->type == CAT_WATCHER) {
            drawCone(c, &qd.gray);
        } else if (c->type == CAT_CHASER) {
            drawCone(c, c->chasing ? &qd.dkGray : &qd.ltGray);
        }
    }
    for (short i = 0; i < gG.catCount; i++) {
        if (gG.cats[i].alive) drawCat(&gG.cats[i]);
    }
}

static void drawPath(void)
{
    if (gG.pathLen <= gG.pathIdx) return;
    PenPat(&qd.gray);
    MoveTo(gG.mousePos.x, gG.mousePos.y);
    for (short i = gG.pathIdx; i < gG.pathLen; i++) {
        LineTo(gG.path[i].x, gG.path[i].y);
    }
    PenPat(&qd.black);
}

static void drawCStr(short x, short y, const char *s)
{
    Str255 ps;
    short n = (short)strlen(s);
    if (n > 255) n = 255;
    ps[0] = (unsigned char)n;
    for (short i = 0; i < n; i++) ps[i + 1] = s[i];
    MoveTo(x, y);
    DrawString(ps);
}

static void drawButton(void)
{
    PenSize(1, 1);
    /* fill with a faint pattern so it stands out from the playfield */
    PenPat(&qd.white);
    PaintRect(&gG.buttonRect);
    PenPat(&qd.black);
    FrameRoundRect(&gG.buttonRect, 6, 6);
    drawCStr(gG.buttonRect.left + 6, gG.buttonRect.bottom - 5, "Random");
}

static void drawHUD(void)
{
    char buf[64];
    if (gG.state == ST_WON) {
        drawCStr(SCREEN_W / 2 - 90, SCREEN_H / 2,
                 "You escaped!  Press R for a new level.");
    } else if (gG.state == ST_CAUGHT) {
        drawCStr(SCREEN_W / 2 - 90, SCREEN_H / 2,
                 "Caught!  Press R for a new level.");
    } else {
        sprintf(buf, "Cheese: %d", gG.cheeseRemaining);
        drawCStr(10, 18, buf);
        if (gG.cheeseRemaining == 0) {
            drawCStr(110, 18, "All collected -- reach the exit!");
        }
    }
    drawButton();
}

static void renderBackground(void)
{
    SetPort(&gBgPort);
    EraseRect(&gBgPort.portRect);
    for (short i = 0; i < gG.wallCount; i++) PaintRect(&gG.walls[i]);
    drawExit();
    drawCheese();
    SetPort(&gOffPort);
}

static void render(void)
{
    SetPort(&gOffPort);
    CopyBits(&gBgBits, &gOffBits, &gBgBits.bounds, &gOffBits.bounds, srcCopy, NULL);
    drawPath();
    drawCats();
    drawMouseChar(gG.mousePos);
    drawHUD();
    SetPort(gWin);
    Rect r = gOffBits.bounds;
    CopyBits(&gOffBits, &((GrafPtr)gWin)->portBits, &r, &r, srcCopy, NULL);
}

/* ---------- Path drawing ---------- */
static void recordPath(void)
{
    SetPort(gWin);
    gG.path[0] = gG.mousePos;
    gG.pathLen = 1;
    gG.pathIdx = 1;
    Pt2 tip = gG.mousePos;

    while (StillDown() && gG.pathLen < MAX_PATH) {
        Point p;
        GetMouse(&p);
        Pt2 cursor; cursor.x = p.h; cursor.y = p.v;

        /* Step toward cursor in 4px increments, sliding around walls. */
        short changed = 0;
        for (short steps = 0; steps < 48 && gG.pathLen < MAX_PATH; steps++) {
            short dx = cursor.x - tip.x, dy = cursor.y - tip.y;
            short adx = iabs(dx), ady = iabs(dy);
            if (adx + ady < 4) break;
            Pt2 desired;
            if (adx >= ady) {
                short sx = dx > 0 ? 4 : -4;
                desired.x = tip.x + sx;
                desired.y = tip.y + (adx ? (short)(((long)dy * 4) / adx) : 0);
            } else {
                short sy = dy > 0 ? 4 : -4;
                desired.y = tip.y + sy;
                desired.x = tip.x + (ady ? (short)(((long)dx * 4) / ady) : 0);
            }
            Pt2 slid = resolveMove(tip, desired, MOUSE_RADIUS);
            if (slid.x == tip.x && slid.y == tip.y) break;
            tip = slid;
            gG.path[gG.pathLen++] = tip;
            changed = 1;
        }
        if (changed) render();
    }
    if (gG.pathLen >= 2) {
        gG.state = ST_FOLLOWING;
    } else {
        gG.pathLen = 0;
        gG.pathIdx = 0;
    }
}

/* ---------- Game step ---------- */
static void checkPickups(void)
{
    short pickupSq = sqrShort(MOUSE_RADIUS + CHEESE_RADIUS);
    for (short i = 0; i < gG.cheeseCount; i++) {
        if (!gG.cheeseAlive[i]) continue;
        short dx = gG.cheese[i].x - gG.mousePos.x;
        short dy = gG.cheese[i].y - gG.mousePos.y;
        if (dx * dx + dy * dy < pickupSq) {
            gG.cheeseAlive[i] = 0;
            gG.cheeseRemaining--;
            renderBackground();
        }
    }
}

static void checkExit(void)
{
    if (gG.cheeseRemaining > 0) return;
    short reach = sqrShort(MOUSE_RADIUS + EXIT_RADIUS - 2);
    short dx = gG.exit.x - gG.mousePos.x;
    short dy = gG.exit.y - gG.mousePos.y;
    if (dx * dx + dy * dy < reach) {
        gG.state = ST_WON;
        gG.pathLen = 0;
        gG.pathIdx = 0;
    }
}

static void stepMouseFollow(void)
{
    if (gG.state != ST_FOLLOWING) return;
    if (gG.pathIdx >= gG.pathLen) {
        gG.state = ST_AIMING;
        gG.pathLen = 0;
        gG.pathIdx = 0;
        return;
    }
    short spd = (short)(MOUSE_SPEED * gDt + 0.5f);
    if (spd < 1) spd = 1;
    Pt2 t = gG.path[gG.pathIdx];
    short dx = t.x - gG.mousePos.x;
    short dy = t.y - gG.mousePos.y;
    short adx = iabs(dx), ady = iabs(dy);
    Pt2 oldMousePos = gG.mousePos;
    if (adx + ady <= spd) {
        gG.mousePos = t;
        gG.pathIdx++;
    } else if (adx > ady) {
        short sx = dx > 0 ? spd : -spd;
        short sy = adx == 0 ? 0 : (short)(((long)dy * spd) / adx);
        gG.mousePos.x += sx;
        gG.mousePos.y += sy;
    } else {
        short sy = dy > 0 ? spd : -spd;
        short sx = ady == 0 ? 0 : (short)(((long)dx * spd) / ady);
        gG.mousePos.x += sx;
        gG.mousePos.y += sy;
    }
    gG.mousePos = resolveMove(oldMousePos, gG.mousePos, MOUSE_RADIUS);
    if (gG.mousePos.x == oldMousePos.x && gG.mousePos.y == oldMousePos.y)
        gG.pathIdx++;
    checkPickups();
    checkExit();
}

static void stepTowardPoint(Pt2 *pos, Pt2 target, short speed)
{
    short dx = target.x - pos->x;
    short dy = target.y - pos->y;
    short adx = iabs(dx), ady = iabs(dy);
    if (adx + ady <= speed) {
        *pos = target;
    } else if (adx > ady) {
        short sx = dx > 0 ? speed : -speed;
        short sy = adx == 0 ? 0 : (short)(((long)dy * speed) / adx);
        pos->x += sx;
        pos->y += sy;
    } else {
        short sy = dy > 0 ? speed : -speed;
        short sx = ady == 0 ? 0 : (short)(((long)dx * speed) / ady);
        pos->x += sx;
        pos->y += sy;
    }
}

static void advancePatrolIdx(Cat *c)
{
    c->patrolCur += c->forward;
    if (c->patrolCur >= c->patrolN) {
        c->forward = -1;
        c->patrolCur = c->patrolN - 2;
        if (c->patrolCur < 0) c->patrolCur = 0;
    } else if (c->patrolCur < 0) {
        c->forward = 1;
        c->patrolCur = c->patrolN > 1 ? 1 : 0;
    }
}

static short pointInRect(Pt2 p, Rect r)
{
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

static void stepCats(void)
{
    for (short i = 0; i < gG.catCount; i++) {
        Cat *c = &gG.cats[i];
        if (!c->alive) continue;

        Pt2 target;
        short speed = CAT_PATROL_SPEED;

        if (c->type == CAT_PATROLLER) {
            if (c->patrolN < 2) continue;
            target = c->patrol[c->patrolCur];
        } else {
            short regionOK = (c->type == CAT_WATCHER) ||
                             pointInRect(gG.mousePos, c->chaseRegion);
            if (canCatSeeMouse(c) && regionOK) {
                c->chasing = 1;
                c->chaseTimer = 30;
            } else if (c->chasing) {
                if (c->chaseTimer > 0) c->chaseTimer--;
                if (c->chaseTimer == 0 ||
                    (c->type == CAT_CHASER && !regionOK))
                    c->chasing = 0;
            }
            if (c->chasing) {
                target = gG.mousePos;
                speed = CAT_CHASE_SPEED;
            } else {
                if (c->patrolN < 2) continue;
                target = c->patrol[c->patrolCur];
            }
        }

        Pt2 oldPos = c->pos;
        short scaledSpd = (short)(speed * gDt + 0.5f);
        if (scaledSpd < 1) scaledSpd = 1;
        stepTowardPoint(&c->pos, target, scaledSpd);
        c->pos = resolveMove(oldPos, c->pos, CAT_RADIUS);

        if (c->pos.x == oldPos.x && c->pos.y == oldPos.y) {
            /* arrived; advance patrol if appropriate */
            if (!(c->type == CAT_CHASER && c->chasing)) {
                advancePatrolIdx(c);
                if (c->patrolN >= 2) setCatFacingFromTarget(c, c->patrol[c->patrolCur]);
            }
        } else {
            /* facing direction = movement direction */
            Pt2 fp;
            fp.x = oldPos.x + (c->pos.x - oldPos.x) * 4;
            fp.y = oldPos.y + (c->pos.y - oldPos.y) * 4;
            setCatFacingFromTarget(c, fp);
        }
    }
}

static void checkCaught(void)
{
    short catchSq = sqrShort(MOUSE_RADIUS + CAT_RADIUS);
    for (short i = 0; i < gG.catCount; i++) {
        Cat *c = &gG.cats[i];
        if (!c->alive) continue;
        short dx = c->pos.x - gG.mousePos.x;
        short dy = c->pos.y - gG.mousePos.y;
        if (dx * dx + dy * dy < catchSq) {
            gG.state = ST_CAUGHT;
            gG.pathLen = 0;
            gG.pathIdx = 0;
            return;
        }
    }
}

int main(void)
{
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    Rect bounds;
    SetRect(&bounds, 4, 44, 4 + SCREEN_W, 44 + SCREEN_H);
    gWin = NewWindow(NULL, &bounds, "\pMouse Caper v007",
                     true, documentProc, (WindowPtr)-1, true, 0);
    SetPort(gWin);

    initOffscreen();
    SetRect(&gG.buttonRect, SCREEN_W - 76, 4, SCREEN_W - 8, 22);
    srand((unsigned)TickCount());
    randomLevel();
    gLastTick = TickCount();

    EventRecord ev;
    short done = 0;
    while (!done) {
        {
            unsigned long now = TickCount();
            unsigned long elapsed = now - gLastTick;
            if (elapsed < 1) elapsed = 1;
            if (elapsed > 10) elapsed = 10;
            gDt = elapsed / 2.0f;
            gLastTick = now;
        }
        if (gG.state != ST_WON && gG.state != ST_CAUGHT) {
            stepMouseFollow();
            stepCats();
            checkCaught();
        }
        render();
        if (WaitNextEvent(everyEvent, &ev, 0, NULL)) {
            switch (ev.what) {
                case mouseDown: {
                    WindowPtr w;
                    short part = FindWindow(ev.where, &w);
                    if (part == inContent && w == gWin) {
                        SetPort(gWin);
                        Point lp = ev.where;
                        GlobalToLocal(&lp);
                        if (PtInRect(lp, &gG.buttonRect)) {
                            randomLevel();
                        } else if (gG.state == ST_AIMING) {
                            recordPath();
                        }
                    } else if (part == inDrag) {
                        Rect db = qd.screenBits.bounds;
                        InsetRect(&db, 4, 24);
                        DragWindow(w, ev.where, &db);
                    } else if (part == inGoAway) {
                        if (TrackGoAway(w, ev.where)) done = 1;
                    }
                    break;
                }
                case keyDown: {
                    char c = ev.message & charCodeMask;
                    if ((ev.modifiers & cmdKey) && (c == 'q' || c == 'Q')) done = 1;
                    if (c == 'r' || c == 'R') randomLevel();
                    break;
                }
                case updateEvt: {
                    BeginUpdate((WindowPtr)ev.message);
                    SetPort(gWin);
                    Rect ur = gOffBits.bounds;
                    CopyBits(&gOffBits, &((GrafPtr)gWin)->portBits, &ur, &ur, srcCopy, NULL);
                    EndUpdate((WindowPtr)ev.message);
                    break;
                }
            }
        }
    }
    DisposeWindow(gWin);
    return 0;
}
