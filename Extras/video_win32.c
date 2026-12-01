/* Janela opcional do Simple Simulator no Windows.
 * Auxílio de IA no desenvolvimento do modo gráfico. A janela usa o charmap
 * para exibir a saída do OUTCHAR e fornece teclas ao INCHAR.
 */
#include "video_win32.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

enum {
    COLUMNS = 40, ROWS = 30, GLYPH_SIZE = 8,
    VIDEO_WIDTH = COLUMNS * GLYPH_SIZE, VIDEO_HEIGHT = ROWS * GLYPH_SIZE,
    CHARMAP_SIZE = 128 * GLYPH_SIZE, KEY_QUEUE_SIZE = 32,
    STEPS_PER_REFRESH = 30000, MENU_STEPS_PER_REFRESH = 750000, REFRESH_HZ = 60,
    MENU_SPEED_FLAG = 1u << 15
};

static struct {
    HWND window;
    uint16_t cells[COLUMNS * ROWS];
    uint8_t glyph_rows[CHARMAP_SIZE];
    uint32_t pixels[VIDEO_HEIGHT][VIDEO_WIDTH];
    bool dirty;
    LARGE_INTEGER frequency, frame_start;
    unsigned char keys[KEY_QUEUE_SIZE];
    unsigned key_read, key_write, held, movement;
} video;

static void load_charmap(const char *path)
{
    FILE *file = fopen(path, "r");
    char line[256], bits[9];
    unsigned first, last, entries = 0;
    if (!file) {
        perror(path);
        exit(EXIT_FAILURE);
    }
    /* O MIF tanto pode definir uma linha do desenho quanto um intervalo
     * de linhas iguais, como [0..7] para preencher um bloco vazio. */
    while (fgets(line, sizeof line, file)) {
        if (sscanf(line, " [ %u .. %u ] : %8[01]", &first, &last, bits) != 3) {
            if (sscanf(line, " %u : %8[01]", &first, bits) != 2)
                continue;
            last = first;
        }
        if (last >= CHARMAP_SIZE || first > last || strlen(bits) != GLYPH_SIZE)
            fail("Linha invalida no CHARMAP.MIF.");
        const int glyph = (int)strtoul(bits, NULL, 2);
        memset(video.glyph_rows + first, glyph, last - first + 1);
        entries++;
    }
    if (ferror(file) || !entries)
        fail("Falha ao ler os desenhos do CHARMAP.MIF.");
    fclose(file);
}

/* OUTCHAR envia o desenho nos 7 bits baixos e a cor nos bits 8 a 11.
 * Cada posição de vídeo ocupa um bloco de 8 × 8 pixels do charmap. */
static void draw_video(HWND window, HDC dc)
{
    static const uint32_t palette[16] = {
        0xffffff, 0xa52a2a, 0x00ff00, 0x6b8e23,
        0x23238e, 0x871f78, 0x008080, 0xe6e8fa,
        0xbebebe, 0xff0000, 0x32cd32, 0xffff00,
        0x0000ff, 0xff1cae, 0x7adb93, 0x000000
    };
    if (video.dirty) {
        for (unsigned i = 0; i < COLUMNS * ROWS; i++) {
            const unsigned cell = video.cells[i];
            const unsigned x = (i % COLUMNS) * GLYPH_SIZE;
            const unsigned y = (i / COLUMNS) * GLYPH_SIZE;
            const unsigned glyph = (cell & 127) * GLYPH_SIZE;
            const uint32_t color = palette[(cell >> 8) & 15];
            for (unsigned row = 0; row < GLYPH_SIZE; row++) {
                const unsigned bits = video.glyph_rows[glyph + row];
                for (unsigned col = 0; col < GLYPH_SIZE; col++)
                    video.pixels[y + row][x + col] = bits & (128u >> col) ? color : 0;
            }
        }
        video.dirty = false;
    }
    RECT client;
    GetClientRect(window, &client);
    const BITMAPINFO bitmap = {
        .bmiHeader = {sizeof(BITMAPINFOHEADER), VIDEO_WIDTH, -VIDEO_HEIGHT, 1, 32, BI_RGB,
                      0, 0, 0, 0, 0}
    };
    StretchDIBits(dc, 0, 0, client.right, client.bottom, 0, 0, VIDEO_WIDTH, VIDEO_HEIGHT,
                  video.pixels, &bitmap, DIB_RGB_COLORS, SRCCOPY);
}

static LRESULT CALLBACK video_event(HWND window, UINT message, WPARAM key, LPARAM data)
{
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(window, &paint);
        draw_video(window, dc);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_CHAR: {
        const unsigned next = (video.key_write + 1) % KEY_QUEUE_SIZE;
        if (key < 128 && next != video.key_read) {
            video.keys[video.key_write] = (unsigned char)key;
            video.key_write = next;
        }
        return 0;
    }
    case WM_KILLFOCUS:
        video.key_read = video.key_write;
        return 0;
    case WM_DESTROY:
        video.window = NULL;
        return 0;
    }
    return DefWindowProcA(window, message, key, data);
}

void video_open(const char *path)
{
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA wc = {0};
    RECT rect = {0, 0, VIDEO_WIDTH * 2, VIDEO_HEIGHT * 2};
    load_charmap(path);
    wc.lpfnWndProc = video_event;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = "SimpleSimulatorICMC";
    if (!RegisterClassA(&wc) || !AdjustWindowRect(&rect, style, FALSE))
        fail("Falha ao preparar a janela de video.");
    video.window = CreateWindowA(wc.lpszClassName, "Simple Simulator - ICMC Invaders",
                                 style, CW_USEDEFAULT, CW_USEDEFAULT,
                                 rect.right - rect.left, rect.bottom - rect.top,
                                 NULL, NULL, instance, NULL);
    if (!video.window)
        fail("Falha ao abrir a janela de video.");
    QueryPerformanceFrequency(&video.frequency);
    ShowWindow(video.window, SW_SHOW);
}

bool video_poll(void)
{
    QueryPerformanceCounter(&video.frame_start);
    MSG message;
    while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
    if (!video.window)
        return false;
    unsigned direction = 0;
    if (GetForegroundWindow() == video.window) {
        const bool left = (GetKeyState('A') & 0x8000) != 0;
        const bool right = (GetKeyState('D') & 0x8000) != 0;
        direction = left && right ? video.held : left ? 128 : right ? 129 : 0;
    }
    /* O jogo lê 128/129 para A/D segurados e 130 ao soltar. */
    video.movement = direction ? direction : video.held ? 130 : 0;
    video.held = direction;
    return true;
}

unsigned video_read_key(void)
{
    if (video.key_read != video.key_write) {
        const unsigned key = video.keys[video.key_read];
        video.key_read = (video.key_read + 1) % KEY_QUEUE_SIZE;
        return key;
    }
    const unsigned movement = video.movement;
    video.movement = 0;
    return movement ? movement : 255;
}

void video_write_cell(uint16_t position, uint16_t value)
{
    if (position < COLUMNS * ROWS && video.cells[position] != value) {
        video.cells[position] = value;
        video.dirty = true;
    }
}

unsigned video_steps(void)
{
    /* O jogo usa o bit 15 da célula zero para acelerar a animação do
     * menu. Esse bit está fora dos campos de glifo e de cor do OUTCHAR. */
    return (video.cells[0] & MENU_SPEED_FLAG) ? MENU_STEPS_PER_REFRESH : STEPS_PER_REFRESH;
}

void video_present(void)
{
    if (video.dirty) {
        InvalidateRect(video.window, NULL, FALSE);
        UpdateWindow(video.window);
    }
    /* A cadência limita a velocidade da CPU no modo de vídeo. Após
     * HALT, a janela continua aberta para mostrar o último quadro. */
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const LONGLONG frequency = video.frequency.QuadPart;
    const LONGLONG remaining = frequency / REFRESH_HZ -
                               (now.QuadPart - video.frame_start.QuadPart);
    if (remaining > 0)
        Sleep((DWORD)((remaining * 1000 + frequency - 1) / frequency));
}
