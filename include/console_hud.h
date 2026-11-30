#pragma once
// ── Gaster_rr ASCII console HUD ──────────────────────────────────────────────
// Allocates a Win32 console alongside the overlay.
// IMPORTANT: after AllocConsole() in a WINDOWS-subsystem exe, stdout/stderr
// still point at the old (invalid) handles. We must freopen them onto the
// new console handles before any printf will work.

#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <io.h>       // _open_osfhandle
#include <fcntl.h>    // _O_TEXT

namespace ConsoleHud {

// inline, not static: static in a header gives every translation unit its own
// handle and its own mutex, so init() in one file leaves the others holding
// INVALID_HANDLE_VALUE and the lock guards nothing across files.
inline HANDLE g_hout = INVALID_HANDLE_VALUE;
inline std::mutex g_mtx;

enum Color : WORD {
    COL_DEFAULT = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE,
    COL_BRIGHT  = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY,
    COL_GREEN   = FOREGROUND_GREEN | FOREGROUND_INTENSITY,
    COL_YELLOW  = FOREGROUND_RED  | FOREGROUND_GREEN | FOREGROUND_INTENSITY,
    COL_RED     = FOREGROUND_RED  | FOREGROUND_INTENSITY,
    COL_CYAN    = FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY,
    COL_GRAY    = FOREGROUND_RED  | FOREGROUND_GREEN | FOREGROUND_BLUE,
};

inline void set_col(Color c) {
    if (g_hout != INVALID_HANDLE_VALUE)
        SetConsoleTextAttribute(g_hout, (WORD)c);
}

inline void init() {
    AllocConsole();

    // ── Re-wire CRT stdout/stderr onto the new console ────────────────────────
    // In a WINDOWS-subsystem exe, printf() writes nowhere after AllocConsole()
    // because the CRT's internal FILE* still holds the old invalid handles.
    // freopen_s forces them onto the new console streams.
    FILE* f = nullptr;
    freopen_s(&f, "CONOUT$", "w", stdout);
    freopen_s(&f, "CONOUT$", "w", stderr);
    freopen_s(&f, "CONIN$",  "r", stdin);

    // Now grab the Win32 handle for SetConsoleTextAttribute
    g_hout = GetStdHandle(STD_OUTPUT_HANDLE);

    // Console buffer size and window
    COORD buf = {120, 3000};
    SetConsoleScreenBufferSize(g_hout, buf);
    SMALL_RECT rect = {0, 0, 119, 35};
    SetConsoleWindowInfo(g_hout, TRUE, &rect);

    // Plain ASCII output — avoid UTF-8 / codepage issues entirely
    SetConsoleOutputCP(1252);

    SetConsoleTitleW(L"Gaster_rr // console");

    // Hide blinking cursor
    CONSOLE_CURSOR_INFO ci{1, FALSE};
    SetConsoleCursorInfo(g_hout, &ci);

    // Print header — pure ASCII, no box-drawing characters
    set_col(COL_CYAN);
    printf("\n");
    printf("  ######## ####     ######  ######## ######## ########      ########  ######## \n");
    printf("  ##        ##     ##    ##    ##    ##       ##     ##     ##     ## ##     ##\n");
    printf("  ##        ##     ##          ##    ##       ##     ##     ##     ## ##     ##\n");
    printf("  ######    ##      ######     ##    ######   ########      ########  ########\n");
    printf("  ##        ##           ##    ##    ##       ##   ##       ##   ##   ##   ## \n");
    printf("  ##        ##     ##    ##    ##    ##       ##    ##      ##    ##  ##    ## \n");
    printf("  ##       ####     ######     ##    ######## ##     ##     ##     ## ##     ##\n");
    set_col(COL_GRAY);
    printf("  -------------------------------------------------------------------------\n");
    set_col(COL_YELLOW);
    printf("  ROB RUN external // read-only // EAC-safe\n");
    set_col(COL_GRAY);
    printf("  -------------------------------------------------------------------------\n\n");
    set_col(COL_DEFAULT);
    fflush(stdout);
}

inline void print_ts() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    set_col(COL_GRAY);
    printf("  [%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    set_col(COL_DEFAULT);
}

inline void log(const char* msg, Color col = COL_DEFAULT) {
    std::lock_guard<std::mutex> lk(g_mtx);
    print_ts();
    set_col(col);
    printf("%s\n", msg);
    set_col(COL_DEFAULT);
    fflush(stdout);
}

inline void log_ok(const char* msg)   { log(msg, COL_GREEN);  }
inline void log_warn(const char* msg) { log(msg, COL_YELLOW); }
inline void log_err(const char* msg)  { log(msg, COL_RED);    }
inline void log_info(const char* msg) { log(msg, COL_CYAN);   }


inline void separator() {
    std::lock_guard<std::mutex> lk(g_mtx);
    set_col(COL_GRAY);
    printf("  -------------------------------------------------------------------------\n");
    set_col(COL_DEFAULT);
    fflush(stdout);
}

inline void close_console() {
    FreeConsole();
}

} // namespace ConsoleHud
