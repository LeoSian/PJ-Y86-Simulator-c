#include "cpu_common.h"

enum
{
    ALU_ADD,
    ALU_SUB,
    ALU_AND,
    ALU_XOR
};

void fetch(CPU *cpu)
{
    uint64_t first = read_mem(cpu, cpu->pc, 1);
    if (cpu->stat != AOK)
        return;

    int op = cpu->icode = first >> 4;
    cpu->ifun = first & 15;
    int max_fun = 0;
    if (op == I_RRMOVQ || op == I_JMP)
        max_fun = 6;
    if (op == I_ALU)
        max_fun = ALU_XOR;
    if (op > I_POPQ || cpu->ifun > max_fun)
    {
        cpu->stat = INS;
        return;
    }
    if (op == I_HALT)
    {
        cpu->stat = HLT;
        return;
    }

    cpu->valP = cpu->pc + 1;
    cpu->rA = cpu->rB = RNONE;
    if ((op >= I_RRMOVQ && op <= I_ALU) || op == I_PUSHQ || op == I_POPQ)
    {
        uint64_t regs = read_mem(cpu, cpu->valP, 1);
        if (cpu->stat != AOK)
            return;
        cpu->valP++;
        cpu->rA = regs >> 4;
        cpu->rB = regs & 15;

        /* 编码中不用的寄存器位必须填 0xf。 */
        int need_a = op != I_IRMOVQ;
        int need_b = op != I_PUSHQ && op != I_POPQ;
        if ((cpu->rA != RNONE) != need_a || (cpu->rB != RNONE) != need_b)
        {
            cpu->stat = INS;
            return;
        }
    }

    if (op == I_IRMOVQ || op == I_RMMOVQ || op == I_MRMOVQ ||
        op == I_JMP || op == I_CALL)
    {
        cpu->valC = read_mem(cpu, cpu->valP, 8);
        cpu->valP += 8;
    }
}
// 取指-译码-执行
void decode(CPU *cpu) // 传入指针，共享数据
{
    int srcA = cpu->rA; // 利用局部变量srcA/B，区分实际需要读取的源寄存器编号
    int srcB = cpu->rB;
    switch (cpu->icode)
    {            // 名称已经标明
    case I_POPQ: // 两者均完成弹栈操作，可以共享
    case I_RET:
        srcA = srcB = RSP; // 均调整为RSP，一个用于产生新栈顶，一个用于旧栈顶数据的读取
        break;
    case I_PUSHQ: // 两者均为入栈操作，可以共享
    case I_CALL:
        srcB = RSP; // srcA存储需要入栈的值，只调整scrB算出新栈顶
        break;
    case I_RRMOVQ: // 两者均写入寄存器，可以共享
    case I_IRMOVQ:
        srcB = RNONE; // srcB为写入的寄存器，不必提供值
        break;
    case I_MRMOVQ:    // mrmovq 8(%rdx), %rax
        srcA = RNONE; // srcA为rax，只需要接受内存读入的值
        break;
    } // 还有剩下5个指令，他们都需要读取ra和rb的值，所以可以不用屏蔽
    cpu->valA = cpu->reg[srcA];
    cpu->valB = cpu->reg[srcB];
}

void execute(CPU *cpu)
{
    uint64_t a = cpu->valA;
    uint64_t b = cpu->valB;
    switch (cpu->icode)
    {
    case I_RRMOVQ:
        cpu->valE = a;
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_JMP:
        cpu->cnd = check_cond(cpu, cpu->ifun);
        break;
    case I_IRMOVQ:
        cpu->valE = cpu->valC;
        break;
    case I_RMMOVQ:
    case I_MRMOVQ:
        cpu->valE = b + cpu->valC;
        break;
    case I_CALL:
    case I_PUSHQ:
        cpu->valE = b - 8;
        break;
    case I_RET:
    case I_POPQ:
        cpu->valE = b + 8;
        break;
    case I_ALU:
        cpu->of = 0;
        switch (cpu->ifun)
        {
        case ALU_ADD:
            cpu->valE = b + a;
            cpu->of = (~(b ^ a) & (b ^ cpu->valE)) >> 63;
            break;
        case ALU_SUB:
            cpu->valE = b - a;
            cpu->of = ((b ^ a) & (b ^ cpu->valE)) >> 63;
            break;
        case ALU_AND:
            cpu->valE = b & a;
            break;
        case ALU_XOR:
            cpu->valE = b ^ a;
            break;
        }
        cpu->zf = cpu->valE == 0;
        cpu->sf = cpu->valE >> 63;
        break;
    }
}

void memory_stage(CPU *cpu)
{
    switch (cpu->icode)
    {
    case I_RMMOVQ:
    case I_PUSHQ:
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;
    case I_CALL:
        write_mem(cpu, cpu->valE, 8, cpu->valP);
        break;
    case I_MRMOVQ:
        cpu->valM = read_mem(cpu, cpu->valE, 8);
        break;
    case I_POPQ:
    case I_RET:
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;
    }
}

void write_back(CPU *cpu)
{
    switch (cpu->icode)
    {
    case I_RRMOVQ:
        if (cpu->cnd)
            cpu->reg[cpu->rB] = cpu->valE;
        break;
    case I_IRMOVQ:
    case I_ALU:
        cpu->reg[cpu->rB] = cpu->valE;
        break;
    case I_MRMOVQ:
        cpu->reg[cpu->rA] = cpu->valM;
        break;
    case I_CALL:
    case I_RET:
    case I_PUSHQ:
    case I_POPQ:
        cpu->reg[RSP] = cpu->valE;
        /* popq %rsp 最终保留的是栈里读出的值。 */
        if (cpu->icode == I_POPQ)
            cpu->reg[cpu->rA] = cpu->valM;
        break;
    }
}

void update_pc(CPU *cpu)
{
    if (cpu->icode == I_CALL || (cpu->icode == I_JMP && cpu->cnd))
        cpu->pc = cpu->valC;
    else if (cpu->icode == I_RET)
        cpu->pc = cpu->valM;
    else
        cpu->pc = cpu->valP;
}
