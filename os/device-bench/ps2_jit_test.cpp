// Run on Linux AArch64 against the patched Play! source. See docs/PLAY_CORES.md.
#include <stddef.h>
#include "MemoryFunction.h"
#include <cassert>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

#ifdef NDEBUG
#error "Build this test with assertions enabled."
#endif

static void exercise(unsigned seed)
{
    // Fill every size class and mix pooled blocks with individual mappings.
    constexpr size_t sizes[] = {12, 128, 129, 256, 257, 512, 513, 1024, 1025, 2048, 2049, 4097};
    std::vector<std::unique_ptr<CMemoryFunction>> blocks(384);
    for(unsigned pass = 0; pass < 4; ++pass)
    {
        for(unsigned i = 0; i < blocks.size(); ++i)
        {
            const unsigned tag = seed + pass + i;
            // mov w1, #tag / str w1, [x0] / ret
            uint32_t code[1025] = {0x52800001U | (tag << 5), 0xb9000001U, 0xd65f03c0U};
            const auto size = sizes[i % (sizeof(sizes) / sizeof(*sizes))];
            blocks[i] = std::make_unique<CMemoryFunction>(code, size);
            assert(blocks[i]->GetSize() == size);
            assert(reinterpret_cast<uintptr_t>(blocks[i]->GetCode()) % 16 == 0);
        }

        for(unsigned j = 0; j < blocks.size(); ++j)
        {
            const unsigned i = (j * 17) % blocks.size();
            auto& block = *blocks[i];
            unsigned value = 0;
            block(&value);
            assert(value == seed + pass + i);
            auto clone = block.CreateInstance();
            clone.BeginModify();
            *static_cast<uint32_t*>(clone.GetCode()) = 0x52800001U;
            clone.EndModify();
            clone(&value);
            assert(value == 0);
            block(&value);
            assert(value == seed + pass + i);
            blocks[i].reset();
        }
    }
}

int main()
{
    std::thread first(exercise, 500);
    std::thread second(exercise, 1000);
    exercise(1500);
    first.join();
    second.join();
}
