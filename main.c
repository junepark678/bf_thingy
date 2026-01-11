/*
OnlineGDB에서 실행해주세요 ^^
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t* bytes;
    size_t length;
} Opcode;

/* Increment current cell */
/* ASM: inc byte ptr [r12 + r13] */
static const uint8_t inc_cell_bytes[] = { 0x43, 0xFE, 0x04, 0x2C };
static const Opcode inc_cell = { inc_cell_bytes, 4 };

/* Decrement current cell */
/* ASM: dec byte ptr [r12 + r13] */
static const uint8_t dec_cell_bytes[] = { 0x43, 0xFE, 0x0C, 0x2C };
static const Opcode dec_cell = { dec_cell_bytes, 4 };

/* Move pointer right */
/* ASM: inc r13 */
static const uint8_t move_right_bytes[] = { 0x49, 0xFF, 0xC5 };
static const Opcode move_right = { move_right_bytes, 3 };

/* Move pointer left */
/* ASM: dec r13 */
static const uint8_t move_left_bytes[] = { 0x49, 0xFF, 0xCD };
static const Opcode move_left = { move_left_bytes, 3 };

/* Compare cell with zero */
/* ASM: cmp byte ptr [r12 + r13], 0 */
static const uint8_t loop_cmp_bytes[] = { 0x43, 0x80, 0x3C, 0x2C, 0x00 };
static const Opcode loop_cmp = { loop_cmp_bytes, 5 };

/* Return instruction */
/* ASM: ret */
static const uint8_t ret_instr_bytes[] = { 0xC3 };
static const Opcode ret_instr = { ret_instr_bytes, 1 };

/* JE rel32 (assembled with 0 displacement placeholder) */
/* ASM: je 0 */
static const uint8_t je_rel_bytes[] = { 0x0F, 0x84, 0x00, 0x00, 0x00, 0x00 };
static const Opcode je_rel = { je_rel_bytes, 6 };

/* JNE rel32 (assembled with 0 displacement placeholder) */
/* ASM: jne 0 */
static const uint8_t jne_rel_bytes[] = { 0x0F, 0x85, 0x00, 0x00, 0x00, 0x00 };
static const Opcode jne_rel = { jne_rel_bytes, 6 };

/* Move imm64 into rax (template; immediate is placeholder) */
/* ASM: mov rax, 0 */
static const uint8_t mov_rax_imm_bytes[] = { 0x48, 0xB8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
static const Opcode mov_rax_imm = { mov_rax_imm_bytes, 10 };

/* Call RAX register */
/* ASM: call rax */
static const uint8_t call_rax_bytes[] = { 0xFF, 0xD0 };
static const Opcode call_rax = { call_rax_bytes, 2 };

static inline void emit_opcode(uint8_t* buffer, size_t* pos, const Opcode* op) {
    for (size_t i = 0; i < op->length; i++) {
        buffer[(*pos)++] = op->bytes[i];
    }
}

typedef struct {
    uint8_t* code;
    size_t position;
    size_t capacity;
} CodeBuffer;

static inline void emit_bytes(CodeBuffer* buf, const uint8_t* bytes, size_t len) {
    if (buf->position + len > buf->capacity) {
        fprintf(stderr, "code buffer overflow\n");
        exit(1);
    }
    memcpy(buf->code + buf->position, bytes, len);
    buf->position += len;
}

static inline void write_int32_at(CodeBuffer* buf, size_t offset, int32_t value) {
    if (offset + 4 > buf->capacity) { fprintf(stderr, "patch out of range\n"); exit(1); }
    memcpy(buf->code + offset, &value, 4);
}

static inline void write_uint64_at(CodeBuffer* buf, size_t offset, uint64_t value) {
    if (offset + 8 > buf->capacity) { fprintf(stderr, "patch out of range\n"); exit(1); }
    memcpy(buf->code + offset, &value, 8);
}

void bf_putchar_reg(void) {
    uint8_t *tape;
    size_t idx;
    asm volatile("mov %%r12, %0" : "=r"(tape));
    asm volatile("mov %%r13, %0" : "=r"(idx));
    putchar(tape[idx]);
    fflush(stdout);
}

void bf_getchar_reg(void) {
    uint8_t *tape;
    size_t idx;
    asm volatile("mov %%r12, %0" : "=r"(tape));
    asm volatile("mov %%r13, %0" : "=r"(idx));
    int ch = getchar();
    if (ch == EOF) tape[idx] = 0; else tape[idx] = (uint8_t)ch;
}

void compile_brainfuck(const char* source, CodeBuffer* buf) {
    typedef struct { size_t open_disp_offset; size_t loop_body_pos; } LoopEntry;
    const size_t MAX_LOOPS = 65536;
    LoopEntry* stack = malloc(sizeof(LoopEntry) * MAX_LOOPS);
    if (!stack) { fprintf(stderr, "out of memory\n"); exit(1); }
    size_t stack_top = 0;

    for (size_t i = 0; source[i]; i++) {
        char c = source[i];
        switch (c) {
            case '+':
                emit_opcode(buf->code, &buf->position, &inc_cell);
                break;
            case '-':
                emit_opcode(buf->code, &buf->position, &dec_cell);
                break;
            case '>':
                emit_opcode(buf->code, &buf->position, &move_right);
                break;
            case '<':
                emit_opcode(buf->code, &buf->position, &move_left);
                break;
            case '[': {
                /* Emit compare */
                emit_opcode(buf->code, &buf->position, &loop_cmp);

                /* Emit JE rel32 with placeholder from generated header */
                emit_opcode(buf->code, &buf->position, &je_rel);

                /* Record the offset of the 4-byte displacement (rel32 at end) */
                size_t disp_offset = buf->position - 4; /* start of disp */
                size_t loop_body = buf->position; /* body starts here */

                if (stack_top >= MAX_LOOPS) { fprintf(stderr, "loop too deep\n"); exit(1); }
                stack[stack_top].open_disp_offset = disp_offset;
                stack[stack_top].loop_body_pos = loop_body;
                stack_top++;
                break;
            }
            case ']': {
                if (stack_top == 0) { fprintf(stderr, "unmatched ']'\n"); exit(1); }
                /* Pop matching '[' info */
                stack_top--;
                size_t open_disp_offset = stack[stack_top].open_disp_offset;
                size_t loop_body = stack[stack_top].loop_body_pos;

                /* Emit compare */
                emit_opcode(buf->code, &buf->position, &loop_cmp);

                /* Emit JNE rel32 to jump back to loop_body (from generated header) */
                emit_opcode(buf->code, &buf->position, &jne_rel);

                /* Calculate displacement for JNE: target = loop_body */
                size_t jne_disp_offset = buf->position - 4;
                int32_t jne_disp = (int32_t)( (int64_t)loop_body - (int64_t)(jne_disp_offset + 4) );
                write_int32_at(buf, jne_disp_offset, jne_disp);

                /* Now patch the earlier JE (from '[') to jump forward to here */
                size_t after_jne = buf->position; /* current position after JNE disp */
                int32_t je_disp = (int32_t)( (int64_t)after_jne - (int64_t)(open_disp_offset + 4) );
                write_int32_at(buf, open_disp_offset, je_disp);
                break;
            }
            case '.': {
                /* Emit mov rax, imm64 (template from header) and patch imm64, then call rax */
                emit_opcode(buf->code, &buf->position, &mov_rax_imm);
                {
                    size_t imm_offset = buf->position - 8; /* last 8 bytes are imm64 */
                    uint64_t addr = (uint64_t)(uintptr_t)bf_putchar_reg;
                    write_uint64_at(buf, imm_offset, addr);
                }
                emit_opcode(buf->code, &buf->position, &call_rax);
                break;
            }
            case ',': {
                emit_opcode(buf->code, &buf->position, &mov_rax_imm);
                {
                    size_t imm_offset = buf->position - 8;
                    uint64_t addr = (uint64_t)(uintptr_t)bf_getchar_reg;
                    write_uint64_at(buf, imm_offset, addr);
                }
                emit_opcode(buf->code, &buf->position, &call_rax);
                break;
            }
            default:
                break;
        }
    }

    if (stack_top != 0) { fprintf(stderr, "unmatched '['\n"); exit(1); }

    /* Emit return */
    emit_opcode(buf->code, &buf->position, &ret_instr);

    free(stack);
}

int main() {
    const char* program = "+++++++++>>,<<[->+++++<]>+++[>-<-]>>+++++[>++++++++++<-]>-<<[>>.<<]>>-.";
    
    CodeBuffer buf = {0};
    buf.capacity = 4096;
    buf.code = mmap(NULL, buf.capacity,
                    PROT_READ | PROT_WRITE | PROT_EXEC,
                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    
    compile_brainfuck(program, &buf);
    
    /* Execute JIT code: put tape pointer into r12 and zero r13 (index) */
    uint8_t tape[30000] = {0};
    /* r12 will be used as base pointer to tape, r13 as current index */
    asm volatile ("mov %0, %%r12" :: "r"(tape));
    asm volatile ("xor %%r13, %%r13" ::: "r13");

    void (*func)(void) = (void(*)(void))buf.code;
    func();
    
    munmap(buf.code, buf.capacity);
    return 0;
}