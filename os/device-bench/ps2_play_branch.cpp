// Compile a constant memory-range check in release mode, as done by Play!
// when the guest constructs a fixed address in the same basic block.
#include "Jitter.h"
#include "Jitter_CodeGenFactory.h"
#include "MemStream.h"
#include "MemoryFunction.h"
#include <cstdio>
#include <cstdint>
#include <initializer_list>

int main()
{
    using namespace Jitter;
    CJitter jit(CreateCodeGen());
    unsigned errors = 0;
    for(uint32_t addr : {0u, 0x03ffffffu, 0x04000000u, 0x1000f000u, 0x70000000u, 0x80000000u, 0xffffffffu})
    {
        Framework::CMemStream code;
        jit.SetStream(&code);
        jit.Begin();
        jit.PushCst(addr);
        jit.PushCst(0x04000000);
        jit.BeginIf(CONDITION_BL);
        jit.PushCst(1);
        jit.PullRel(0);
        jit.Else();
        jit.PushCst(0);
        jit.PullRel(0);
        jit.EndIf();
        jit.End();
        CMemoryFunction fn(code.GetBuffer(), code.GetSize());
        alignas(16) uint32_t result[4] = {2};
        fn(result);
        if(result[0] != (addr < 0x04000000u))
        {
            std::printf("wrong branch for %08x, direct=%u\n", addr, result[0]);
            ++errors;
        }
    }
    std::printf("%u of 7 incorrect\n", errors);
    return errors != 0;
}
