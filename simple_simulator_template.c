/*
 * Simple Simulator do processador ICMC, baseado no template didático
 * de Eduardo Valle Simões e na adaptação para Windows de Miguel Filippo.
 * Projeto original: https://github.com/simoesusp/Processador-ICMC
 *
 * A CPU usa a mesma memória para programa, dados e pilha. O ciclo fica
 * dividido em fetch_word (busca), decode (decodificação) e execute (execução).
 * --trace mostra o estado da CPU ao fim de cada instrução. No Windows,
 * --video abre uma janela ligada à memória de vídeo do OUTCHAR.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <conio.h>
#include <windows.h>
#endif

enum { NUM_WORDS = 32768, MAX_STEPS = 1000000 };
/* Os valores abaixo são os seis bits de opcode definidos pelo processador. */
enum Opcode {
    NOP = 0, JMP = 2, CALL = 3, RTS = 4, PUSH = 5, POP = 6, SETC = 8,
    BREAKP = 14, HALT = 15, SHIFT = 16, LAND = 18, LOR = 19, LXOR = 20,
    LNOT = 21, CMP = 22, ADD = 32, SUB = 33, MULT = 34, DIV = 35,
    INC = 36, LMOD = 37, LOAD = 48, STORE = 49, OUTCHAR = 50, MOV = 51,
    INCHAR = 53, LOADN = 56, LOADI = 60, STOREI = 61
};
enum Flag {
    GREATER = 0, LESSER = 1, EQUAL = 2, ZERO = 3, CARRY = 4,
    OVERFLOW = 5, DIV_BY_ZERO = 6, STACK_OVERFLOW = 7,
    STACK_UNDERFLOW = 8, NEGATIVE = 9
};

typedef struct {
    uint16_t memory[NUM_WORDS];
    uint16_t reg[8];
    /* PC: próxima palavra; IR: instrução atual; SP: topo livre da pilha;
     * FR: flags; MAR: último endereço acessado pela CPU. */
    uint16_t pc, ir, sp, fr, mar;
    bool halted;
    const unsigned char *keys;
} Cpu;

typedef struct {
    unsigned opcode, rx, ry, rz, cond, low;
} Instruction;

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

#ifdef _WIN32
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
    bool enabled, dirty;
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

static void open_video(const char *path)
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
    video.enabled = true;
    ShowWindow(video.window, SW_SHOW);
}

static void poll_video(void)
{
    MSG message;
    while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
    if (!video.window)
        return;
    unsigned direction = 0;
    if (GetForegroundWindow() == video.window) {
        const bool left = (GetKeyState('A') & 0x8000) != 0;
        const bool right = (GetKeyState('D') & 0x8000) != 0;
        direction = left && right ? video.held : left ? 128 : right ? 129 : 0;
    }
    /* O jogo lê 128/129 para A/D segurados e 130 ao soltar. */
    video.movement = direction ? direction : video.held ? 130 : 0;
    video.held = direction;
}
#endif

static void flag_set(Cpu *cpu, enum Flag bit, bool enabled)
{
    const unsigned mask = 1u << bit;
    if (enabled)
        cpu->fr |= mask;
    else
        cpu->fr &= ~mask;
}

static bool flag_get(const Cpu *cpu, enum Flag bit)
{
    return (cpu->fr & (1u << bit)) != 0;
}

/* MAR recebe o endereço antes de uma leitura ou escrita na memória. */
static uint16_t memory_read(Cpu *cpu, uint16_t address)
{
    if (address >= NUM_WORDS)
        fail("Endereco de leitura fora da memoria.");
    cpu->mar = address;
    return cpu->memory[address];
}

static void memory_write(Cpu *cpu, uint16_t address, uint16_t value)
{
    if (address >= NUM_WORDS)
        fail("Endereco de escrita fora da memoria.");
    cpu->mar = address;
    cpu->memory[address] = value;
}

static uint16_t fetch_word(Cpu *cpu)
{
    /* LOAD, STORE, LOADN e desvios buscam uma segunda palavra como operando. */
    const uint16_t word = memory_read(cpu, cpu->pc);
    cpu->pc++;
    return word;
}

static Instruction decode(uint16_t ir)
{
    /* Os campos se sobrepõem. Cada opcode decide quais deles usar. */
    Instruction ins = {ir >> 10, (ir >> 7) & 7, (ir >> 4) & 7,
                       (ir >> 1) & 7, (ir >> 6) & 15, ir & 127};
    return ins;
}

/* A pilha cresce para endereços menores. SP aponta para a próxima casa
 * livre, por isso PUSH grava antes de decrementar e POP faz o inverso. */
static void push(Cpu *cpu, uint16_t value)
{
    if (cpu->sp == 0 || cpu->sp >= NUM_WORDS) {
        flag_set(cpu, STACK_OVERFLOW, true);
        fail("Estouro da pilha.");
    }
    memory_write(cpu, cpu->sp, value);
    cpu->sp--;
}

static uint16_t pop(Cpu *cpu)
{
    if (cpu->sp >= NUM_WORDS - 1) {
        flag_set(cpu, STACK_UNDERFLOW, true);
        fail("Tentativa de ler uma pilha vazia.");
    }
    cpu->sp++;
    return memory_read(cpu, cpu->sp);
}

static bool branch_taken(const Cpu *cpu, unsigned condition)
{
    /* JMP e CALL compartilham as condições. CMP atualiza as três flags
     * usadas para testar igualdade e ordem entre os valores. */
    switch (condition) {
    case 0:  return true;
    case 1:  return flag_get(cpu, EQUAL);
    case 2:  return !flag_get(cpu, EQUAL);
    case 3:  return flag_get(cpu, ZERO);
    case 4:  return !flag_get(cpu, ZERO);
    case 5:  return flag_get(cpu, CARRY);
    case 6:  return !flag_get(cpu, CARRY);
    case 7:  return flag_get(cpu, GREATER);
    case 8:  return flag_get(cpu, LESSER);
    case 9:  return flag_get(cpu, EQUAL) || flag_get(cpu, GREATER);
    case 10: return flag_get(cpu, EQUAL) || flag_get(cpu, LESSER);
    case 11: return flag_get(cpu, OVERFLOW);
    case 12: return !flag_get(cpu, OVERFLOW);
    case 13: return flag_get(cpu, DIV_BY_ZERO);
    case 14: return flag_get(cpu, NEGATIVE);
    default: return false;
    }
}

static uint16_t shift(uint16_t value, unsigned mode, unsigned count)
{
    const uint32_t x = value;
    const uint32_t ones = UINT16_MAX;
    if (count == 0)
        return value;
    switch (mode) {
    case 0: return (uint16_t)(x << count);
    case 1: return (uint16_t)(~((ones ^ x) << count));
    case 2: return (uint16_t)(x >> count);
    case 3: return (uint16_t)(~((ones ^ x) >> count));
    case 4: case 5: return (uint16_t)((x << count) | (x >> (16 - count)));
    default: return (uint16_t)((x >> count) | (x << (16 - count)));
    }
}

/* A ULA calcula com espaço extra para detectar estouro. O registrador
 * recebe os 16 bits baixos, e cada operação atualiza as flags que usa. */
static void alu(Cpu *cpu, Instruction ins)
{
    const uint32_t x = cpu->reg[ins.ry], y = cpu->reg[ins.rz];
    const unsigned carry = (ins.low & 1) && flag_get(cpu, CARRY);
    uint32_t value;
    switch (ins.opcode) {
    case ADD:
        value = x + y + carry;
        flag_set(cpu, CARRY, value > UINT16_MAX);
        break;
    case SUB: {
        const int32_t difference = (int32_t)x - (int32_t)y + (int32_t)carry;
        value = (uint32_t)difference;
        flag_set(cpu, NEGATIVE, difference < 0);
        break;
    }
    case MULT:
        value = x * y + carry;
        flag_set(cpu, OVERFLOW, value > UINT16_MAX);
        break;
    case DIV:
    case LMOD:
        flag_set(cpu, DIV_BY_ZERO, y == 0);
        value = y == 0 ? 0 : (ins.opcode == DIV ? x / y + carry : x % y);
        break;
    case LAND: value = x & y; break;
    case LOR:  value = x | y; break;
    case LXOR: value = x ^ y; break;
    case LNOT: value = ~x; break;
    case INC:
        value = (ins.low & 64) ? (uint32_t)cpu->reg[ins.rx] - 1u
                               : (uint32_t)cpu->reg[ins.rx] + 1u;
        break;
    case SHIFT: value = shift(cpu->reg[ins.rx], ins.ry, ins.low & 15); break;
    default: fail("Operacao invalida na ULA."); return;
    }
    cpu->reg[ins.rx] = (uint16_t)value;
    flag_set(cpu, ZERO, cpu->reg[ins.rx] == 0);
}

static unsigned read_key(Cpu *cpu)
{
    /* O INCHAR recebe 255 quando não há tecla disponível. */
    if (*cpu->keys)
        return *cpu->keys++;
#ifdef _WIN32
    if (video.enabled) {
        if (video.key_read != video.key_write) {
            const unsigned key = video.keys[video.key_read];
            video.key_read = (video.key_read + 1) % KEY_QUEUE_SIZE;
            return key;
        }
        const unsigned movement = video.movement;
        video.movement = 0;
        return movement ? movement : 255;
    }
    if (_kbhit()) {
        const int key = _getch();
        if (key == 0 || key == 224) {
            (void)_getch();
            return 255;
        }
        return (unsigned)key & 255;
    }
#endif
    return 255;
}

/* Cada case representa a execução de uma instrução. RX e RY apontam
 * para os registradores selecionados na decodificação. */
static void execute(Cpu *cpu, Instruction ins)
{
    uint16_t *rx = &cpu->reg[ins.rx];
    uint16_t *ry = &cpu->reg[ins.ry];
    uint16_t address;
    switch (ins.opcode) {
    case LOADN:
        if (ins.low & 1)
            cpu->sp = fetch_word(cpu);
        else
            *rx = fetch_word(cpu);
        break;
    case LOAD:
        address = fetch_word(cpu);
        *rx = memory_read(cpu, address);
        break;
    case STORE:
        /* STORE grava RX no endereço que vem logo após o opcode. */
        address = fetch_word(cpu);
        memory_write(cpu, address, *rx);
        break;
    case LOADI: *rx = memory_read(cpu, *ry); break;
    case STOREI: memory_write(cpu, *rx, *ry); break;
    case MOV:
        if ((ins.low & 3) == 0)
            *rx = *ry;
        else if ((ins.low & 3) == 1)
            *rx = cpu->sp;
        else
            cpu->sp = *rx;
        break;
    case ADD: case SUB: case MULT: case DIV: case LMOD: case INC:
    case LAND: case LOR: case LXOR: case LNOT: case SHIFT:
        alu(cpu, ins);
        break;
    case CMP:
        flag_set(cpu, EQUAL, *rx == *ry);
        flag_set(cpu, LESSER, *rx < *ry);
        flag_set(cpu, GREATER, *rx > *ry);
        break;
    case JMP:
    case CALL:
        address = fetch_word(cpu);
        if (branch_taken(cpu, ins.cond)) {
            /* A busca do destino já avançou o PC até a instrução de retorno.
             * CALL guarda esse PC na pilha e RTS o recupera. */
            if (ins.opcode == CALL)
                push(cpu, cpu->pc);
            cpu->pc = address;
        }
        break;
    case RTS: cpu->pc = pop(cpu); break;
    case PUSH: push(cpu, (ins.low & 64) ? cpu->fr : *rx); break;
    case POP:
        if (ins.low & 64)
            cpu->fr = pop(cpu);
        else
            *rx = pop(cpu);
        break;
    case SETC: flag_set(cpu, CARRY, (ins.cond & 8) != 0); break;
    case INCHAR: *rx = (uint16_t)read_key(cpu); break;
    case OUTCHAR:
#ifdef _WIN32
        if (video.enabled) {
            if (*ry < COLUMNS * ROWS && video.cells[*ry] != *rx) {
                video.cells[*ry] = *rx;
                video.dirty = true;
            }
            break;
        }
#endif
        putchar(*rx & 127);
        break;
    case NOP: break;
    case BREAKP:
        fprintf(stderr, "BREAKP: pressione Enter para prosseguir.\n");
        (void)getchar();
        break;
    case HALT: cpu->halted = true; break;
    default:
        fprintf(stderr, "Opcode %u desconhecido em PC=%04X.\n",
                ins.opcode, (unsigned)(cpu->pc - 1u));
        exit(EXIT_FAILURE);
    }
}

/* Carrega as palavras de um MIF com endereços decimais e dados binários,
 * formato que o montador da disciplina produz. */
static void load_mif(Cpu *cpu, const char *path)
{
    FILE *file = fopen(path, "r");
    char line[256];
    unsigned words = 0;
    if (!file) {
        perror(path);
        exit(EXIT_FAILURE);
    }
    while (fgets(line, sizeof line, file)) {
        char *colon = strchr(line, ':');
        char *end;
        unsigned long address, word;
        const char *bits;
        if (!colon || strstr(line, "--") != NULL)
            continue;
        address = strtoul(line, &end, 10);
        while (*end == ' ' || *end == '\t') end++;
        if (end != colon || address >= NUM_WORDS)
            fail("Endereco invalido no MIF.");
        bits = colon + 1 + strspn(colon + 1, " \t");
        if (strspn(bits, "01") != 16)
            fail("Palavra do MIF deve conter 16 bits.");
        word = strtoul(bits, &end, 2);
        while (*end == ' ' || *end == '\t') end++;
        if (*end != ';')
            fail("Faltou ponto e virgula no MIF.");
        cpu->memory[address] = (uint16_t)word;
        words++;
    }
    if (ferror(file))
        fail("Erro de leitura do MIF.");
    fclose(file);
    if (!words)
        fail("Nenhuma palavra encontrada no MIF.");
}

static void trace_step(const Cpu *cpu, uint16_t before)
{
    fprintf(stderr, "%04X -> PC=%04X IR=%04X MAR=%04X SP=%04X FR=%04X",
            before, cpu->pc, cpu->ir, cpu->mar, cpu->sp, cpu->fr);
    for (unsigned i = 0; i < 8; i++)
        fprintf(stderr, " R%u=%04X", i, cpu->reg[i]);
    fputc('\n', stderr);
}

/* A janela executa a CPU em lotes para intercalar pintura e teclado. */
static void run_steps(Cpu *cpu, unsigned count, bool trace)
{
    for (unsigned step = 0; !cpu->halted && step < count; step++) {
        const uint16_t before = cpu->pc;
        cpu->ir = fetch_word(cpu);
        execute(cpu, decode(cpu->ir));
        if (trace)
            trace_step(cpu, before);
    }
}

#ifdef _WIN32
static void run_video(Cpu *cpu, bool trace)
{
    LARGE_INTEGER frequency, start, now;
    QueryPerformanceFrequency(&frequency);
    while (video.window) {
        QueryPerformanceCounter(&start);
        poll_video();
        if (!video.window)
            break;
        /* O jogo usa o bit 15 da célula zero para acelerar a animação do
         * menu. Esse bit está fora dos campos de glifo e de cor do OUTCHAR. */
        const unsigned steps = video.cells[0] & MENU_SPEED_FLAG ?
                               MENU_STEPS_PER_REFRESH : STEPS_PER_REFRESH;
        run_steps(cpu, steps, trace);
        if (video.dirty) {
            InvalidateRect(video.window, NULL, FALSE);
            UpdateWindow(video.window);
        }
        /* A cadência limita a velocidade da CPU no modo de vídeo. Após
         * HALT, a janela continua aberta para mostrar o último quadro. */
        QueryPerformanceCounter(&now);
        const LONGLONG remaining = frequency.QuadPart / REFRESH_HZ -
                                   (now.QuadPart - start.QuadPart);
        if (remaining > 0)
            Sleep((DWORD)((remaining * 1000 + frequency.QuadPart - 1) / frequency.QuadPart));
    }
}
#endif

int main(int argc, char **argv)
{
    static Cpu cpu;
    const char *path = "cpuram.mif";
#ifdef _WIN32
    const char *charmap = NULL;
#endif
    bool trace = false, has_path = false;
    cpu.sp = NUM_WORDS - 1;
    cpu.keys = (const unsigned char *)"";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--trace") == 0)
            trace = true;
        else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc)
            cpu.keys = (const unsigned char *)argv[++i];
#ifdef _WIN32
        else if (strcmp(argv[i], "--video") == 0 && i + 1 < argc)
            charmap = argv[++i];
#endif
        else if (argv[i][0] != '-' && !has_path) {
            path = argv[i];
            has_path = true;
        } else
            fail("Uso: simple_simulator [programa.mif] [--trace] [--keys texto]"
#ifdef _WIN32
                 " [--video CHARMAP.MIF]"
#endif
            );
    }
    load_mif(&cpu, path);

#ifdef _WIN32
    if (charmap) {
        open_video(charmap);
        run_video(&cpu, trace);
        return EXIT_SUCCESS;
    }
#endif
    run_steps(&cpu, MAX_STEPS, trace);
    if (!cpu.halted)
        fail("Limite de instrucoes atingido antes de HALT.");
    putchar('\n');
    return EXIT_SUCCESS;
}
