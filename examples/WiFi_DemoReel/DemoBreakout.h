// Breakout. Original sketch by Enrique Albertos (public domain), condensed from
// this library's Breakout2 port. It plays itself until you touch the screen.
#pragma once
#include "DemoCommon.h"

namespace breakout {

constexpr int16_t  COLS = 8, ROWS = 8, BRICK_W = DISP_W / COLS, BRICK_H = 22, GAP = 2;
constexpr int16_t  WALL_TOP = 90, BAR = 36, PADDLE_W = 70, PADDLE_H = 10, BALL = 10;
constexpr int16_t  PADDLE_Y = DISP_H - 34;
constexpr uint32_t FRAME_MS = 33;

static uint8_t  wall[ROWS];
static float    bx, by, vx, vy;
static int16_t  paddle, lives, score;
static uint32_t lastTouch = 0, nextFrame = 0;
static bool     touchedOnce = false;

static uint16_t rowColour(int r)
{
    const uint16_t c[ROWS] = { RED, RED, ORANGE, ORANGE, GREEN, GREEN, YELLOW, YELLOW };
    return c[r];
}

static void brick(int c, int r, uint16_t colour)
{
    display.fillRect(c * BRICK_W + GAP, WALL_TOP + r * BRICK_H + GAP,
                     BRICK_W - 2 * GAP, BRICK_H - 2 * GAP, colour);
}

static void status()
{
    display.fillRect(0, 0, DISP_W, BAR, NAVY);
    for (int i = 0; i < lives; i++) display.fillCircle(18 + i * 22, BAR / 2, 7, YELLOW);
    char buf[8];
    snprintf(buf, sizeof(buf), "%04d", score);
    display.setTextSize(3);
    display.setTextColor(YELLOW);
    display.setCursor(DISP_W - 80, 8);
    display.print(buf);
}

static void newGame()
{
    memset(wall, 0xFF, sizeof(wall));
    lives = 3;
    score = 0;
    paddle = (DISP_W - PADDLE_W) / 2;
    bx = DISP_W / 2; by = 400; vx = 4.3f; vy = -6.0f;
}

static void start()
{
    newGame();
    touchedOnce = false;
    display.fillScreen(BLACK);
    status();
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; c < COLS; c++) brick(c, r, rowColour(r));
}

static bool hitWall(float x, float y)
{
    if (y < WALL_TOP || y >= WALL_TOP + ROWS * BRICK_H || x < 0 || x >= DISP_W) return false;
    const int c = (int)x / BRICK_W, r = ((int)y - WALL_TOP) / BRICK_H;
    if (!(wall[r] & (1 << c))) return false;
    wall[r] &= ~(1 << c);
    brick(c, r, BLACK);
    score += 7 - 2 * (r / 2);
    status();
    return true;
}

static void step()
{
    if ((int32_t)(millis() - nextFrame) < 0) return;
    nextFrame = millis() + FRAME_MS;

    const int16_t oldPaddle = paddle;
    const TSPoint p = ts.getPoint();
    if (p.z > RemoteTouchScreen::MINPRESSURE) {
        lastTouch = millis();
        touchedOnce = true;
        paddle = constrain(p.x - PADDLE_W / 2, 0, DISP_W - PADDLE_W);
    } else if (!touchedOnce || millis() - lastTouch > 3000) {
        const int16_t want = constrain((int)bx - PADDLE_W / 2 + (vx > 0 ? 12 : -12), 0, DISP_W - PADDLE_W);
        paddle += constrain(want - paddle, -9, 9);
    }

    display.fillRect((int16_t)bx, (int16_t)by, BALL, BALL, BLACK);
    bx += vx;
    by += vy;
    if (bx <= 0)              { bx = 0;             vx =  fabsf(vx); }
    if (bx >= DISP_W - BALL)  { bx = DISP_W - BALL; vx = -fabsf(vx); }
    if (by <= BAR)            { by = BAR;           vy =  fabsf(vy); }

    const float lead = vy < 0 ? by : by + BALL;
    if (hitWall(bx + BALL / 2, lead)) vy = -vy;

    if (vy > 0 && by + BALL >= PADDLE_Y && by + BALL <= PADDLE_Y + PADDLE_H + vy &&
        bx + BALL >= paddle && bx <= paddle + PADDLE_W) {
        by = PADDLE_Y - BALL;
        vy = -fabsf(vy);
        vx = (bx + BALL / 2 - (paddle + PADDLE_W / 2)) / (PADDLE_W / 2) * 5.5f;
        if (fabsf(vx) < 1.5f) vx = vx < 0 ? -1.5f : 1.5f;
    }

    bool cleared = true;
    for (int r = 0; r < ROWS; r++) cleared = cleared && wall[r] == 0;
    if (by >= DISP_H - BALL) {
        lives--;
        bx = DISP_W / 2; by = 400; vy = -6.0f;
        status();
    }
    if (lives <= 0 || cleared) { start(); return; }

    if (paddle != oldPaddle) display.fillRect(oldPaddle, PADDLE_Y, PADDLE_W, PADDLE_H, BLACK);
    display.fillRoundRect(paddle, PADDLE_Y, PADDLE_W, PADDLE_H, 4, CYAN);
    display.fillRect((int16_t)bx, (int16_t)by, BALL, BALL, WHITE);
}

} // namespace breakout
