/*
 * Simple Simulator do processador ICMC, baseado no template didatico
 * de Eduardo Valle Simoes distribuido na disciplina de Organizacao de
 * Computadores e na adaptacao para Windows de Miguel Filippo.
 * Projeto original: https://github.com/simoesusp/Processador-ICMC
 *
 * Esta versao executa palavras de 16 bits do montador ICMC em um terminal.
 * O ciclo separa busca, decodificacao e execucao. A memoria de programa
 * tambem guarda os dados e a pilha. --trace mostra o estado a cada instrucao.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <conio.h>
#endif

enum { NUM_WORDS = 32768, MAX_STEPS = 1000000 };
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

/* MAR recebe o endereco antes de uma leitura ou escrita no barramento. */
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
    const uint16_t word = memory_read(cpu, cpu->pc);
    cpu->pc++;
    return word;
}

static Instruction decode(uint16_t ir)
{
    Instruction ins = {ir >> 10, (ir >> 7) & 7, (ir >> 4) & 7,
                       (ir >> 1) & 7, (ir >> 6) & 15, ir & 127};
    return ins;
}

/* Na pilha descendente, SP indica a proxima casa livre. */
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

/* A ULA calcula com espaco extra para detectar estouro. O registrador
 * recebe os 16 bits baixos, e FR guarda as condicoes do resultado. */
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
    if (*cpu->keys)
        return *cpu->keys++;
#ifdef _WIN32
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
            /* Neste modelo o PC ja aponta para a instrucao de retorno. */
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
        /* O Simple Simulator tem saida de terminal em ordem de execucao. */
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

/* Carrega as palavras de um MIF com enderecos decimais e dados binarios,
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

int main(int argc, char **argv)
{
    static Cpu cpu;
    const char *path = "cpuram.mif";
    bool trace = false, has_path = false;
    cpu.sp = NUM_WORDS - 1;
    cpu.keys = (const unsigned char *)"";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--trace") == 0)
            trace = true;
        else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc)
            cpu.keys = (const unsigned char *)argv[++i];
        else if (argv[i][0] != '-' && !has_path) {
            path = argv[i];
            has_path = true;
        } else
            fail("Uso: simple_simulator [programa.mif] [--trace] [--keys texto]");
    }
    load_mif(&cpu, path);

    /* Busca -> decodifica -> executa. HALT encerra o programa. */
    for (unsigned step = 0; !cpu.halted && step < MAX_STEPS; step++) {
        const uint16_t before = cpu.pc;
        cpu.ir = fetch_word(&cpu);
        execute(&cpu, decode(cpu.ir));
        if (trace)
            trace_step(&cpu, before);
    }
    if (!cpu.halted)
        fail("Limite de instrucoes atingido antes de HALT.");
    putchar('\n');
    return EXIT_SUCCESS;
}
