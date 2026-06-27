/* BUILD:   gcc -std=c11 -fopenmp space_defender.c -o space_defender \
 $(pkg-config --cflags --libs sdl2) $(pkg-config --cflags --libs SDL2_ttf) */

// RUN:   ./space_defender <broj_asteroida> <cilj_poena>

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <omp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// dimenzije, konstante
#define WIDTH   800
#define HEIGHT  600

#define PLAYER_W 60
#define PLAYER_H 15
#define BULLET_W 4
#define BULLET_H 10
#define AST_SIZE 32

#define PLAYER_SPEED 7
#define BULLET_SPEED 9

// tezinski sistem
#define AST_SPEED_BASE       1.5f
#define AST_SPEED_PER_POINT  0.25f
#define AST_SPEED_MAX        8.0f

#define MAX_BULLETS      64
#define FIRE_COOLDOWN_MS 200
#define FPS_TARGET       60

typedef struct { float x, y; bool active; } Bullet;

typedef struct {
    float x, y;
    bool  alive;
    int   id;
} Asteroid;

typedef struct {
    // igrač
    float player_x, player_y;

    // ulazi
    bool key_left, key_right, key_fire;

    // metci
    Bullet bullets[MAX_BULLETS];

    // asteroidi
    Asteroid* asts;
    int num_asts;

    // skor i cilj
    int score, win_score;

    // stanja
    bool running, game_over, you_won;

    // render resursi
    SDL_Window*   window;
    SDL_Renderer* renderer;

    // font za skor
    TTF_Font* font;

    // tajmeri
    Uint32 last_fire_ms;
} GameState;

static GameState G;
static omp_lock_t g_lock;  // kritične sekcije

static float rand_x(float margin) {
    float r = (float)rand() / (float)RAND_MAX;
    return margin + r * (WIDTH - 2.0f * margin);
}

static bool bullet_hits_asteroid(const Bullet* b, const Asteroid* a) {
    if (!b->active || !a->alive) return false;
    float bx = b->x - BULLET_W/2.0f;
    float by = b->y - BULLET_H;
    float ax = a->x - AST_SIZE/2.0f;
    float ay = a->y - AST_SIZE/2.0f;
    return !( (bx + BULLET_W) < ax || (ax + AST_SIZE) < bx ||
              (by + BULLET_H) < ay || (ay + AST_SIZE) < by );
}

static void respawn_asteroid(Asteroid* a) {
    a->x = rand_x(30.0f);
    a->y = -AST_SIZE - 10.0f;
    a->alive = true;
}

// crtanje pravougaonika
static void draw_rect(SDL_Renderer* r, int cx, int cy, int w, int h, Uint8 R, Uint8 Gc, Uint8 B) {
    SDL_Rect rr = { cx - w/2, cy - h/2, w, h };
    SDL_SetRenderDrawColor(r, R, Gc, B, 255);
    SDL_RenderFillRect(r, &rr);
}

// skor u gornjem lijevom uglu
static void draw_score(SDL_Renderer* renderer, TTF_Font* font, int score, int goal) {
    if (!font) return;
    char buf[64];
    snprintf(buf, sizeof(buf), "Score: %d / %d", score, goal);
    SDL_Color white = (SDL_Color){240,240,240,255};
    SDL_Surface* surf = TTF_RenderText_Blended(font, buf, white);
    if (!surf) return;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, surf);
    SDL_FreeSurface(surf);
    if (!tex) return;
    SDL_Rect dst = { 10, 8, 0, 0 };
    SDL_QueryTexture(tex, NULL, NULL, &dst.w, &dst.h);
    SDL_RenderCopy(renderer, tex, NULL, &dst);
    SDL_DestroyTexture(tex);
}

static void update_window_title_with_score(void) {
    char buf[160];
    int s; float spd;
    omp_set_lock(&g_lock);
    s = G.score;
    spd = AST_SPEED_BASE + AST_SPEED_PER_POINT * (float)s;
    if (spd > AST_SPEED_MAX) spd = AST_SPEED_MAX;
    snprintf(buf, sizeof(buf), "Space Defender - Score: %d / %d  |  Speed: %.2f px/f",
             G.score, G.win_score, spd);
    omp_unset_lock(&g_lock);
    SDL_SetWindowTitle(G.window, buf);
}

// petlja igrača, nit 1
static void player_loop(void) {
    while (1) {
        // snapshot inputa i stanja
        bool running, L, R, F;
        float px, py;
        Uint32 now, last_fire;
        omp_set_lock(&g_lock);
        running = G.running;
        L = G.key_left; R = G.key_right; F = G.key_fire;
        px = G.player_x; py = G.player_y;
        now = SDL_GetTicks();
        last_fire = G.last_fire_ms;
        omp_unset_lock(&g_lock);

        if (!running) break;

        // kretanje, kopiramo u lok kopije
        if (L) px -= PLAYER_SPEED;
        if (R) px += PLAYER_SPEED;
        if (px < PLAYER_W/2.0f) px = PLAYER_W/2.0f;
        if (px > WIDTH - PLAYER_W/2.0f) px = WIDTH - PLAYER_W/2.0f;

        // pucanje, pod lokom na kratko
        if (F && (now - last_fire) >= FIRE_COOLDOWN_MS) {
            omp_set_lock(&g_lock);
            for (int i=0;i<MAX_BULLETS;i++) {
                if (!G.bullets[i].active) {
                    G.bullets[i].active = true;
                    G.bullets[i].x = px;
                    G.bullets[i].y = py - PLAYER_H/2.0f - BULLET_H;
                    G.last_fire_ms = now;
                    break;
                }
            }
            omp_unset_lock(&g_lock);
        }

        // metci i upis pozicije igrača
        omp_set_lock(&g_lock);
        G.player_x = px; G.player_y = py;
        for (int i=0;i<MAX_BULLETS;i++) {
            if (!G.bullets[i].active) continue;
            G.bullets[i].y -= BULLET_SPEED;
            if (G.bullets[i].y < -BULLET_H) G.bullets[i].active = false;
        }
        omp_unset_lock(&g_lock);

        SDL_Delay(1000/FPS_TARGET);
    }
}

// petlja asteroida, nit 2+i
static void asteroid_loop(int idx) {
    while (1) {
        // snapshot za brzinu i provjere
        bool running;
        int score_now;
        omp_set_lock(&g_lock);
        running = G.running;
        if (!running || idx >= G.num_asts) { omp_unset_lock(&g_lock); break; }
        score_now = G.score;
        omp_unset_lock(&g_lock);

        float speed = AST_SPEED_BASE + AST_SPEED_PER_POINT * (float)score_now;
        if (speed > AST_SPEED_MAX) speed = AST_SPEED_MAX;

        // pomjeranje i dno
        omp_set_lock(&g_lock);
        Asteroid* a = &G.asts[idx];
        a->y += speed;
        if (a->y >= HEIGHT - AST_SIZE/2.0f) {
            G.game_over = true;
            G.running   = false;
            omp_unset_lock(&g_lock);
            break;
        }
        omp_unset_lock(&g_lock);

        // kolizije s mecima 
        for (int i=0;i<MAX_BULLETS; ++i) {
            // brzi snapshot
            Bullet b; Asteroid a_snap;
            omp_set_lock(&g_lock);
            bool still = G.running;
            if (!still) { omp_unset_lock(&g_lock); break; }
            b = G.bullets[i];
            a_snap = *a;
            omp_unset_lock(&g_lock);

            if (!b.active) continue;
            if (bullet_hits_asteroid(&b, &a_snap)) {
                omp_set_lock(&g_lock);
                if (G.running && G.bullets[i].active && bullet_hits_asteroid(&G.bullets[i], a)) {
                    G.bullets[i].active = false;
                    G.score += 1;
                    if (G.score >= G.win_score) {
                        G.you_won = true;
                        G.running = false;
                    }
                    respawn_asteroid(a);
                }
                omp_unset_lock(&g_lock);
                break;
            }
        }

        SDL_Delay(1000/FPS_TARGET);
    }
}

// render/input petlja 
static void render_input_loop(void) {
    Uint32 frame_ms = 1000 / FPS_TARGET;
    while (1) {
        // input
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) {
                omp_set_lock(&g_lock); G.running = false; omp_unset_lock(&g_lock);
            } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
                omp_set_lock(&g_lock); G.running = false; omp_unset_lock(&g_lock);
            }
        }

        // snapshot input flagova- tastatura
        const Uint8* ks = SDL_GetKeyboardState(NULL);
        omp_set_lock(&g_lock);
        G.key_left  = ks[SDL_SCANCODE_A] || ks[SDL_SCANCODE_LEFT];
        G.key_right = ks[SDL_SCANCODE_D] || ks[SDL_SCANCODE_RIGHT];
        G.key_fire  = ks[SDL_SCANCODE_W] || ks[SDL_SCANCODE_SPACE];
        bool still = G.running;
        omp_unset_lock(&g_lock);
        if (!still) break;

        // snapshot za crtanje pod lokom na kratko
        float px, py;
        int score_now, goal_now, nasts;
        Bullet bullets_copy[MAX_BULLETS];
        Asteroid* asts_copy = NULL;

        omp_set_lock(&g_lock);
        px = G.player_x; py = G.player_y;
        memcpy(bullets_copy, G.bullets, sizeof(G.bullets));
        nasts = G.num_asts;
        if (nasts > 0) {
            asts_copy = (Asteroid*)malloc(sizeof(Asteroid)*nasts);
            if (asts_copy) memcpy(asts_copy, G.asts, sizeof(Asteroid)*nasts);
        }
        score_now = G.score; goal_now = G.win_score;
        omp_unset_lock(&g_lock);

        // render, bez loka
        SDL_SetRenderDrawColor(G.renderer, 10, 10, 20, 255);
        SDL_RenderClear(G.renderer);

        // igrač
        draw_rect(G.renderer, (int)px, (int)py, PLAYER_W, PLAYER_H, 60, 200, 255);

        // metci
        for (int i=0;i<MAX_BULLETS;i++) {
            if (!bullets_copy[i].active) continue;
            draw_rect(G.renderer, (int)bullets_copy[i].x, (int)bullets_copy[i].y,
                      BULLET_W, BULLET_H, 230, 230, 230);
        }

        // asteroidi
        if (asts_copy) {
            for (int i=0;i<nasts;i++) {
                if (!asts_copy[i].alive) continue;
                draw_rect(G.renderer, (int)asts_copy[i].x, (int)asts_copy[i].y,
                          AST_SIZE, AST_SIZE, 120, 180, 80);
            }
        }

        // skor u uglu 
        draw_score(G.renderer, G.font, score_now, goal_now);

        update_window_title_with_score();
        SDL_RenderPresent(G.renderer);

        if (asts_copy) free(asts_copy);
        SDL_Delay(frame_ms);
    }
}

int main(int argc, char** argv) {
    srand((unsigned)time(NULL));

    int num_asts = 2, win_score = 10;
    if (argc >= 2) { int v = atoi(argv[1]); if (v >= 1) num_asts = v; }
    if (argc >= 3) { int v = atoi(argv[2]); if (v >= 1) win_score = v; }

    memset(&G, 0, sizeof(G));
    G.player_x = WIDTH/2.0f;
    G.player_y = HEIGHT - 40.0f;
    G.num_asts = num_asts;
    G.win_score = win_score;
    G.running = true;

    G.asts = (Asteroid*)calloc(G.num_asts, sizeof(Asteroid));
    for (int i=0;i<G.num_asts;i++) {
        G.asts[i].id = i;
        G.asts[i].x = rand_x(30.0f);
        G.asts[i].y = -AST_SIZE - 50.0f * i;
        G.asts[i].alive = true;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init error: %s\n", SDL_GetError());
        return 1;
    }
    if (TTF_Init() != 0) {
        fprintf(stderr, "TTF_Init error: %s\n", TTF_GetError());
        // skor u title baru
    }
    G.font = NULL;
    if (TTF_WasInit()) {
        G.font = TTF_OpenFont("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 16);
        if (!G.font) fprintf(stderr, "TTF_OpenFont warn: %s (fallback: no on-screen text)\n", TTF_GetError());
    }

    G.window = SDL_CreateWindow("Space Defender", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                WIDTH, HEIGHT, SDL_WINDOW_SHOWN);
    if (!G.window) {
        fprintf(stderr, "SDL_CreateWindow error: %s\n", SDL_GetError());
        if (G.font) TTF_CloseFont(G.font);
        if (TTF_WasInit()) TTF_Quit();
        SDL_Quit();
        return 1;
    }
    G.renderer = SDL_CreateRenderer(G.window, -1, SDL_RENDERER_ACCELERATED);
    if (!G.renderer) {
        fprintf(stderr, "SDL_CreateRenderer error: %s\n", SDL_GetError());
        SDL_DestroyWindow(G.window);
        if (G.font) TTF_CloseFont(G.font);
        if (TTF_WasInit()) TTF_Quit();
        SDL_Quit();
        return 1;
    }

    omp_init_lock(&g_lock);

    // jedna paralelna regija:
    //  nit 0 (master) = render_input_loop SDLov uslov
    //  nit 1          = player_loop
    //  nit 2..N       = asteroid_loop(i-2)
    int total_threads = 2 + G.num_asts;
    #pragma omp parallel num_threads(total_threads) default(none) shared(G, g_lock)
    {
        int tid = omp_get_thread_num();
        if (tid == 0) {
            // render u glavnoj niti
            render_input_loop();
        } else if (tid == 1) {
            player_loop();
        } else {
            int idx = tid - 2;
            asteroid_loop(idx);
        }
    }

    // ishod prikaži u naslovu
    if (G.you_won) SDL_SetWindowTitle(G.window, "Space Defender - YOU WON!");
    else if (G.game_over) SDL_SetWindowTitle(G.window, "Space Defender - GAME OVER");
    else SDL_SetWindowTitle(G.window, "Space Defender - EXIT");
    SDL_Delay(500);

    // čišćenje
    omp_destroy_lock(&g_lock);
    free(G.asts);
    if (G.font) TTF_CloseFont(G.font);
    if (TTF_WasInit()) TTF_Quit();
    SDL_DestroyRenderer(G.renderer);
    SDL_DestroyWindow(G.window);
    SDL_Quit();
    return 0;
}
