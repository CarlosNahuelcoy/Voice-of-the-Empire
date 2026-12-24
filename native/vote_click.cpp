// Clicks on the adviser button that the game leaves unanswered.
//
// The button is the game's own: a click on it runs a script, and the script tells the DLL to open the window. But
// the game runs the script of such a button only once per game day, so while it is paused every click after the
// first one does nothing. This knows where the button is and says when a click on it has had no answer, so that
// the DLL opens the window itself. The clicks reach the game as always; nothing is blocked or repeated.
//
// Its place is not taken for granted: the first click that the game answers shows which of the known bars is in
// use, and from then on the whole button counts. In an unknown bar, only the places that have worked.
#include "vote_common.h"
#include <algorithm>
#include <mutex>

struct Box { int x0, x1, y0, y1; };      // distances from the lower right corner of the game, in pixels
static const Box kButtons[] = {          // at interface scale 1
    { 336, 396, 4, 33 },                 // the game's own bar, measured on a picture of the game
    { 15, 75, 52, 81 },                  // UI Overhaul Dynamic (see vote_guipatch.cpp)
    { 115, 175, 52, 81 },                // the same, on screens 3440 wide or more
};
static const int kWait = 300;            // ms the game has to answer (it takes a frame or two)

static std::mutex g_mx;
static Box g_spot; static int g_w = 0, g_h = 0;            // the button, for a game window of this size
static struct { int x, y; ULONGLONG at; } g_down, g_last;  // last press, last click
static ULONGLONG g_before = 0;                             // the click before the last one
static bool g_closing = false;                             // the last click put the chat away
static bool g_waiting = false, g_attended = false;         // the last one was on the button: no answer yet / the DLL opened

static bool In(const Box& b, int x, int y, int m) { return x >= b.x0 - m && x <= b.x1 + m && y >= b.y0 - m && y <= b.y1 + m; }

// `hiddenAt`: when the chat was last put away by a click elsewhere. That click may reach us just after it.
void Click_Down(int x, int y, int w, int h, bool chatOpen, ULONGLONG hiddenAt, ULONGLONG now) {
    std::lock_guard<std::mutex> l(g_mx);
    bool justHidden = hiddenAt && now < hiddenAt + 600;
    bool seen = g_down.at && (g_down.at >= hiddenAt || (g_closing && g_down.at + 600 >= hiddenAt));   // that click was an earlier one
    g_closing = chatOpen || (justHidden && !seen);
    g_down = { w - x, h - y, now };
    g_waiting = false;
}

void Click_Up(int x, int y, int w, int h, ULONGLONG now) {
    std::lock_guard<std::mutex> l(g_mx);
    g_before = g_last.at; g_last = { w - x, h - y, now };
    g_attended = false;
    if (g_closing) { g_last.at = 0; return; }
    g_waiting = g_w == w && g_h == h && In(g_spot, g_last.x, g_last.y, 0) && In(g_spot, g_down.x, g_down.y, 0);
    if (g_w != w || g_h != h) { g_w = w; g_h = h; g_spot = { 0, -1, 0, -1 }; }
}

// The game has answered a click on the button. False if the DLL had already attended that click.
bool Click_Answered(ULONGLONG now, double scale) {
    std::lock_guard<std::mutex> l(g_mx);
    g_waiting = false;
    if (g_attended) { g_attended = false; return false; }
    if (!g_last.at || now - g_last.at > 1500) return true;
    for (Box b : kButtons) {
        b = { (int)(b.x0 * scale), (int)(b.x1 * scale), (int)(b.y0 * scale), (int)(b.y1 * scale) };
        if (!In(b, g_last.x, g_last.y, 1)) continue;
        if (g_spot.x0 != b.x0 || g_spot.y0 != b.y0) Log("Botón del consejero localizado (clic a %d,%d de la esquina; escala %.2f).", g_last.x, g_last.y, scale);
        g_spot = b; return true;
    }
    if (g_before && now - g_before < 1500) return true;   // two clicks: no telling which of them it was
    const int m = 6;
    Box n = { g_last.x - m, g_last.x + m, g_last.y - m, g_last.y + m };
    if (g_spot.x1 >= g_spot.x0) n = { (std::min)(g_spot.x0, n.x0), (std::max)(g_spot.x1, n.x1), (std::min)(g_spot.y0, n.y0), (std::max)(g_spot.y1, n.y1) };
    if (n.x1 - n.x0 > 130 * scale || n.y1 - n.y0 > 80 * scale) return true;   // larger than the button: something else opened the window
    if (g_spot.x1 < g_spot.x0) Log("Botón del consejero en un sitio no previsto (clic a %d,%d de la esquina; escala %.2f).", g_last.x, g_last.y, scale);
    g_spot = n;
    return true;
}

// True once for each click on the button that the game has not answered in time.
bool Click_Lost(ULONGLONG now) {
    std::lock_guard<std::mutex> l(g_mx);
    if (!g_waiting || now < g_last.at + kWait) return false;
    g_waiting = false; g_attended = true; return true;
}

bool Click_WasClosing() { std::lock_guard<std::mutex> l(g_mx); return g_closing; }
