/* ---------------------------------------------------------------
 *  djgpp-allegro — a game's skeleton with Allegro 4 (DJGPP):
 *   - the screen: 640x480 in 16-bit color through VESA
 *     (set_gfx_mode), drawn in a memory bitmap and blitted whole
 *     each frame (double buffering, no flicker);
 *   - sprites: balls drawn once into bitmaps of their own, then
 *     put with draw_sprite: their mask color (magenta in 16-bit
 *     color) is not drawn;
 *   - a timer (install_int_ex) that keeps the game's speed the
 *     same on any machine: the logic runs 60 times a second;
 *   - the mouse: its sprite over the buffer; a click adds a ball;
 *   - the keyboard: key[] as the keys are held.
 *  Click: a ball where the mouse is; ESC quits.
 * --------------------------------------------------------------- */
#include <allegro.h>

#define BALLS 64

typedef struct {
    float x, y, dx, dy;
    BITMAP *look;
} Ball;

static Ball balls[BALLS];
static int count;
static BITMAP *looks[4];
static volatile int ticks;      /* moved on by the timer */

static void tick(void)
{
    ticks++;
}
END_OF_FUNCTION(tick)

/* a ball's sprite: shaded rings, the rest the mask color */
static BITMAP *make_ball(int r, int red, int green, int blue)
{
    BITMAP *b = create_bitmap(r * 2, r * 2);
    int i;
    clear_to_color(b, bitmap_mask_color(b));
    for (i = r; i > 0; i--) {
        int k = 255 - i * 200 / r;
        circlefill(b, r - (r - i) / 3, r - (r - i) / 3, i,
                   makecol(red * k / 255, green * k / 255, blue * k / 255));
    }
    return b;
}

static void add_ball(int x, int y)
{
    Ball *b = &balls[count % BALLS];
    b->x = (float)x;
    b->y = (float)y;
    b->dx = (float)(rand() % 600 - 300) / 100;
    b->dy = (float)(rand() % 600 - 300) / 100;
    b->look = looks[count % 4];
    if (count < BALLS) count++;
}

/* the logic, once a tick: move, bounce off the edges */
static void move(void)
{
    int i;
    for (i = 0; i < count; i++) {
        Ball *b = &balls[i];
        b->x += b->dx;
        b->y += b->dy;
        b->dy += 0.05f;                                     /* gravity */
        if (b->x < 0 || b->x > SCREEN_W - b->look->w) b->dx = -b->dx;
        if (b->y > SCREEN_H - b->look->h) { b->dy = -b->dy * 0.9f; b->y = SCREEN_H - b->look->h; }
        if (b->y < 0) b->dy = -b->dy;
    }
}

int main(void)
{
    BITMAP *buffer;
    int i, was = 0;
    allegro_init();
    install_keyboard();
    install_mouse();
    install_timer();
    set_color_depth(16);
    if (set_gfx_mode(GFX_AUTODETECT, 640, 480, 0, 0) != 0) {
        allegro_message("No 640x480 in 16-bit color: %s\n", allegro_error);
        return 1;
    }
    LOCK_VARIABLE(ticks);
    LOCK_FUNCTION(tick);
    install_int_ex(tick, BPS_TO_TIMER(60));
    buffer = create_bitmap(SCREEN_W, SCREEN_H);
    looks[0] = make_ball(16, 255, 80, 80);
    looks[1] = make_ball(12, 80, 255, 80);
    looks[2] = make_ball(20, 80, 140, 255);
    looks[3] = make_ball(10, 255, 230, 80);
    for (i = 0; i < 8; i++) add_ball(40 + i * 70, 40 + (i % 3) * 30);

    while (!key[KEY_ESC]) {
        while (ticks > 0) {                                 /* the logic catches up */
            move();
            ticks--;
        }
        if ((mouse_b & 1) && !was) add_ball(mouse_x, mouse_y);
        was = mouse_b & 1;
        clear_to_color(buffer, makecol(0, 0, 40));
        for (i = 0; i < SCREEN_H; i += 40) hline(buffer, 0, i, SCREEN_W, makecol(0, 0, 90));
        for (i = 0; i < count; i++)
            draw_sprite(buffer, balls[i].look, (int)balls[i].x, (int)balls[i].y);
        textprintf_ex(buffer, font, 8, 8, makecol(255, 255, 255), -1,
                      "Allegro %s, %s: %d balls. Click: a ball; ESC quits",
                      ALLEGRO_VERSION_STR, gfx_driver->name, count);
        draw_sprite(buffer, mouse_sprite, mouse_x, mouse_y);
        vsync();
        blit(buffer, screen, 0, 0, 0, 0, SCREEN_W, SCREEN_H);
    }
    destroy_bitmap(buffer);
    return 0;
}
END_OF_MAIN()
