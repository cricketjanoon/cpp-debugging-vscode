// =====================================================================
//  EXAMPLE 06 - Pointers, addresses, and the Memory Inspector
// =====================================================================
//
//  WHAT A POINTER REALLY IS
//  ------------------------
//  A pointer is an integer. On x86-64 Linux it is a 64-bit unsigned
//  integer holding a byte offset into your process's virtual address
//  space. That is the entire concept. `int* p` means "this 64-bit
//  integer should be interpreted as the address of an int".
//
//  The type does not live in the pointer. It lives in the compiler's
//  head (and in the debug info). That is why:
//      - casting a pointer changes nothing at runtime
//      - `p + 1` advances by sizeof(*p) bytes, not by 1
//      - a wrong cast gives you nonsense, not an error
//
//  WHAT YOUR ADDRESS SPACE LOOKS LIKE (typical Linux x86-64)
//
//      0x7fff_ffff_ffff   +-------------------+
//                         |  kernel (invisible)|
//      0x7fff_xxxx_xxxx   +-------------------+
//                         |  stack  (grows DOWN)|   locals, parameters
//                         |         |          |
//                         |         v          |
//                         |                    |
//                         |         ^          |
//                         |         |          |
//                         |  heap   (grows UP) |   new / malloc
//      0x5555_5555_xxxx   +-------------------+
//                         |  .bss  (zeroed globals)
//                         |  .data (initialised globals)
//                         |  .rodata (string literals, const)
//                         |  .text (your machine code)
//      0x0000_0000_0000   +-------------------+   NULL lives here
//
//  You can MEASURE this instead of trusting the picture. That is what
//  this example does: it prints and lets you inspect addresses from
//  every region, so the map stops being abstract.
//
//  THE MEMORY INSPECTOR
//  --------------------
//  VS Code (with the C/C++ extension) can show raw bytes. In the
//  VARIABLES panel, hover a variable and click the little binary/chip
//  icon ("View Binary Data" / "Show in Memory Inspector"). A hex editor
//  opens showing the bytes at that address, live.
//
//  The same thing from the DEBUG CONSOLE, which always works:
//      -exec x/32xb &hdr        32 bytes, hex
//      -exec x/8xw buffer       8 words (4 bytes each), hex
//      -exec x/4xg &ptr         4 giant words (8 bytes each)
//      -exec x/s name           as a C string
//      -exec x/16i $rip         16 machine instructions at the PC
//
//  The x command is: x/ COUNT FORMAT SIZE  ADDRESS
//      formats: x hex  d dec  u unsigned  t binary  c char  s string  i instr
//      sizes:   b 1    h 2    w 4          g 8
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstdint>
#include <cstring>
#include <cstdio>

// ---- things that live in different memory regions --------------------
int                 g_initialised   = 0xDEADBEEF;   // .data
int                 g_zero;                         // .bss
const char* const   g_literal       = "hello world";// pointer in .data,
                                                    // text in .rodata

struct Packet {
    std::uint8_t  version;      // offset 0
    std::uint8_t  type;         // offset 1
    std::uint16_t length;       // offset 2
    std::uint32_t sequence;     // offset 4
    std::uint64_t timestamp;    // offset 8
    char          tag[8];       // offset 16
};  // total: 24 bytes. Work out WHY from the offsets - that is padding.

static void show_region(const char* what, const void* p)
{
    std::printf("%-22s %p\n", what, p);
}

int main()
{
    // ---- stack ------------------------------------------------------
    int         local_int   = 42;
    double      local_dbl   = 3.14159;
    char        local_buf[16];
    std::memcpy(local_buf, "stack-bytes", 12);

    // ---- heap -------------------------------------------------------
    int*          heap_int   = new int(1234);
    int*          heap_array = new int[8];
    for (int i = 0; i < 8; ++i) heap_array[i] = (i + 1) * 100;

    std::vector<int>  vec{ 11, 22, 33, 44, 55 };
    std::string       small = "short";                 // likely SSO: on stack
    std::string       big   = "a string long enough to force a heap allocation";

    Packet pkt{};
    pkt.version   = 1;
    pkt.type      = 7;
    pkt.length    = 0x0140;          // 320
    pkt.sequence  = 0xCAFEBABE;
    pkt.timestamp = 0x0000016E2A3B4C5Dull;
    std::memcpy(pkt.tag, "PKT-TAG", 8);

    // ---- pointer arithmetic -----------------------------------------
    int*  p0 = heap_array;
    int*  p3 = heap_array + 3;
    char* c0 = reinterpret_cast<char*>(heap_array);
    char* c3 = reinterpret_cast<char*>(heap_array) + 3;

    std::cout << "=== where things live ===\n";
    show_region("code (main)",        reinterpret_cast<const void*>(&main));
    show_region(".rodata (literal)",  static_cast<const void*>(g_literal));
    show_region(".data  (g_init)",    &g_initialised);
    show_region(".bss   (g_zero)",    &g_zero);
    show_region("heap   (new int)",   heap_int);
    show_region("heap   (new int[])", heap_array);
    show_region("heap   (big string)",static_cast<const void*>(big.data()));
    show_region("stack  (local_int)", &local_int);
    show_region("stack  (local_dbl)", &local_dbl);
    show_region("stack  (local_buf)", local_buf);
    show_region("stack? (small str)", static_cast<const void*>(small.data()));

    std::cout << "\n=== pointer arithmetic ===\n";
    std::printf("p0 = %p   p3 = %p   difference = %ld bytes, %ld ints\n",
                (void*)p0, (void*)p3,
                (long)((char*)p3 - (char*)p0), (long)(p3 - p0));
    std::printf("c0 = %p   c3 = %p   difference = %ld bytes\n",
                (void*)c0, (void*)c3, (long)(c3 - c0));

    // =================================================================
    //  <<< BREAKPOINT >>> on the next line. This is where the README's
    //  memory-inspection exercises happen.
    // =================================================================
    std::cout << "\nstop here and inspect memory (see README)\n";

    std::cout << "sizeof(Packet) = " << sizeof(Packet)
              << "  (fields total " << (1+1+2+4+8+8) << " - where did the rest go?)\n";
    std::cout << "offsetof timestamp = "
              << (reinterpret_cast<char*>(&pkt.timestamp) - reinterpret_cast<char*>(&pkt))
              << '\n';

    delete   heap_int;
    delete[] heap_array;
    return 0;
}
