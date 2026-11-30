#pragma once
// ── Gaster_rr ASCII console HUD ──────────────────────────────────────────────
// Allocates a Win32 console window alongside the overlay.
// Provides log(), set_status(), and the attach loop UI.
// No injection, no driver — read-only side-channel display only.

#include <Windows.h>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>
#include <mutex>

namespace ConsoleHud {

static HANDLE g_hout = INVALID_HANDLE_VALUE;
static std::mutex g_mtx;

// ANSI-style colours via SetConsoleTextAttribute
enum Color : WORD {
    COL_DEFAULT = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE,
    COL_BRIGHT  = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY,
    COL_GREEN   = FOREGROUND_GREEN | FOREGROUND_INTENSITY,
    COL_YELLOW  = FOREGROUND_RED  | FOREGROUND_GREEN | FOREGROUND_INTENSITY,
    COL_RED     = FOREGROUND_RED  | FOREGROUND_INTENSITY,
    COL_CYAN    = FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY,
    COL_GRAY    = FOREGROUND_RED  | FOREGROUND_GREEN | FOREGROUND_BLUE,
    COL_DARK    = FOREGROUND_RED  | FOREGROUND_GREEN,  // dark yellow / brown
};

static void set_col(Color c) {
    if (g_hout != INVALID_HANDLE_VALUE)
        SetConsoleTextAttribute(g_hout, (WORD)c);
}

static void init() {
    AllocConsole();
    g_hout = GetStdHandle(STD_OUTPUT_HANDLE);

    // Resize console buffer
    COORD buf = {120, 3000};
    SetConsoleScreenBufferSize(g_hout, buf);
    SMALL_RECT rect = {0, 0, 119, 35};
    SetConsoleWindowInfo(g_hout, TRUE, &rect);

    // UTF-8 output
    SetConsoleOutputCP(CP_UTF8);

    // Window title
    SetConsoleTitleW(L"Gaster_rr // console");

    // Hide cursor
    CONSOLE_CURSOR_INFO ci{1, FALSE};
    SetConsoleCursorInfo(g_hout, &ci);

    // Print header
    set_col(COL_CYAN);
    printf("\n");
    printf("  ██████╗  █████╗ ███████╗████████╗███████╗██████╗     ██████╗ ██████╗ \n");
    printf("  ██╔════╝ ██╔══██╗██╔════╝╚══██╔══╝██╔════╝██╔══██╗    ██╔══██╗██╔══██╗\n");
    printf("  ██║  ███╗███████║███████╗   ██║   █████╗  ██████╔╝    ██████╔╝██████╔╝\n");
    printf("  ██║   ██║██╔══██║╚════██║   ██║   ██╔══╝  ██╔══██╗    ██╔══██╗██╔══██╗\n");
    printf("  ╚██████╔╝██║  ██║███████║   ██║   ███████╗██║  ██║    ██║  ██║██║  ██║\n");
    printf("   ╚═════╝ ╚═╝  ╚═╝╚══════╝   ╚═╝   ╚══════╝╚═╝  ╚═╝    ╚═╝  ╚═╝╚═╝  ╚═╝\n");
    set_col(COL_GRAY);
    printf("  ─────────────────────────────────────────────────────────────────────\n");
    set_col(COL_YELLOW);
    printf("  ROB RUN external // read-only // EAC-safe\n");
    set_col(COL_GRAY);
    printf("  ─────────────────────────────────────────────────────────────────────\n\n");
    set_col(COL_DEFAULT);
}

// Timestamp prefix
static void print_ts() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    set_col(COL_GRAY);
    printf("  [%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    set_col(COL_DEFAULT);
}

static void log(const char* msg, Color col = COL_DEFAULT) {
    std::lock_guard<std::mutex> lk(g_mtx);
    print_ts();
    set_col(col);
    printf("%s\n", msg);
    set_col(COL_DEFAULT);
}

static void log_ok(const char* msg)   { log(msg, COL_GREEN);  }
static void log_warn(const char* msg) { log(msg, COL_YELLOW); }
static void log_err(const char* msg)  { log(msg, COL_RED);    }
static void log_info(const char* msg) { log(msg, COL_CYAN);   }

// Status bar: overwrites current line
static void set_status(const char* msg, Color col = COL_YELLOW) {
    std::lock_guard<std::mutex> lk(g_mtx);
    // Move to column 0 of current line
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    GetConsoleScreenBufferInfo(g_hout, &csbi);
    COORD pos = {0, csbi.dwCursorPosition.Y};
    SetConsoleCursorPosition(g_hout, pos);
    set_col(col);
    printf("  >> %-100s", msg); // pad to clear previous text
    set_col(COL_DEFAULT);
}

// Separator line
static void separator() {
    std::lock_guard<std::mutex> lk(g_mtx);
    set_col(COL_GRAY);
    printf("  ─────────────────────────────────────────────────────────────────────\n");
    set_col(COL_DEFAULT);
}

static void close_console() {
    FreeConsole();
}

} // namespace ConsoleHud
