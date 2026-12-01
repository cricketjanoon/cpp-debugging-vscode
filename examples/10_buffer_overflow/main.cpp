// =====================================================================
//  EXAMPLE 10 - Buffer overflow, and meeting AddressSanitizer
// =====================================================================
//
//  WHAT AN OVERFLOW ACTUALLY DOES
//  ------------------------------
//  Writing past the end of an array does not "error". It writes to the
//  bytes that happen to be next in memory. What lives there decides
//  what you see:
//
//    next to a STACK array   -> other locals, the saved frame pointer,
//                               the RETURN ADDRESS. Corrupting the
//                               return address makes the function
//                               return to an arbitrary place: a crash
//                               with a nonsense call stack, or, in
//                               hostile hands, code execution.
//
//    next to a HEAP array    -> the allocator's own bookkeeping header
//                               for the NEXT block. The program runs on
//                               happily and then dies much later inside
//                               malloc/free with "corrupted size vs.
//                               prev_size" - a crash that points at
//                               completely innocent code.
//
//    next to a STRUCT FIELD  -> a sibling field silently changes.
//                               (That was example 09.)
//
//  THE DEFINING PROPERTY: the crash is far away from the cause, in
//  space and in time. No amount of staring at the crash site helps.
//  You need a tool that checks every access as it happens.
//
//  ADDRESSSANITIZER
//  ----------------
//  Compile with -fsanitize=address and the compiler instruments every
//  load and store. Around every allocation it places "redzones" -
//  poisoned bytes that are not part of your object. Touching a redzone
//  is reported immediately, with:
//      - the exact source line of the bad access
//      - whether it was a read or a write, and of how many bytes
//      - which object you overran, where it was allocated, and by how
//        many bytes you missed
//
//  Cost: about 2x slower, 3x more memory. That is cheap enough to run
//  your entire test suite under it, which is exactly what you should do.
//
//  WHAT ASAN DOES NOT CATCH
//      - reads/writes that stay inside the object but hit the wrong
//        field (use a watchpoint, example 09)
//      - overflows between fields of the same struct (by default)
//      - data races (use ThreadSanitizer, example 23)
//      - integer overflow (use UBSan, example 14)
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdio>
#include <cstdlib>

// ---------------------------------------------------------------------
//  CASE 1 - stack buffer overflow. The oldest bug in C.
// ---------------------------------------------------------------------
// NOTE ON LAYOUT: the compiler is free to place stack variables in any
// order, and GCC's stack protector (-fstack-protector-strong, on by
// default on RHEL) deliberately moves ARRAYS above scalars so that an
// overflow hits the canary rather than your other locals. That is good
// for security and inconvenient for a demonstration.
//
// To make the overrun land somewhere predictable, the buffer and its
// neighbour go in a struct: member order inside a struct IS guaranteed.
struct HeaderFrame {
    char key[16];
    int  canary;            // sits immediately after key[]
    char value[32];
};

void parse_header_line(const char* input)
{
    HeaderFrame f;
    std::memset(&f, 0, sizeof f);
    f.canary = 0xABCD;

    const char* colon = std::strchr(input, ':');
    if (!colon) return;

    std::size_t key_len = static_cast<std::size_t>(colon - input);

    // BUG: key_len is not checked against sizeof(f.key).
    // <<< BREAKPOINT >>> here. In WATCH put:
    //      key_len
    //      sizeof f.key
    //      key_len < sizeof f.key      <- the invariant that must hold
    //      f.canary,x                  <- watch this get destroyed
    std::memcpy(f.key, input, key_len);
    f.key[key_len] = '\0';

    std::strcpy(f.value, colon + 1);    // BUG: no length check either

    std::printf("  key='%s' value='%s' canary=0x%X %s\n",
                f.key, f.value, f.canary,
                f.canary == 0xABCD ? "(intact)" : "*** CLOBBERED ***");
}

// ---------------------------------------------------------------------
//  CASE 2 - heap buffer overflow, off by exactly one.
//  Note how the program survives it and dies later, somewhere else.
// ---------------------------------------------------------------------
char* duplicate_string_bad(const char* src)
{
    std::size_t len = std::strlen(src);

    // BUG: no room for the terminating '\0'. Needs len + 1.
    char* copy = new char[len];

    // <<< BREAKPOINT >>> here. WATCH:
    //      len
    //      len + 1             <- what we actually needed
    std::memcpy(copy, src, len);
    copy[len] = '\0';           // <-- writes copy[len], one past the end
    return copy;
}

// ---------------------------------------------------------------------
//  CASE 3 - reading past the end. Silent, and wrong.
// ---------------------------------------------------------------------
int sum_window(const int* data, std::size_t n, std::size_t window)
{
    int sum = 0;
    // BUG: if window > n we read past the array.
    for (std::size_t i = 0; i < window; ++i) {
        sum += data[i];
    }
    (void)n;
    return sum;
}

// ---------------------------------------------------------------------
//  CASE 4 - the global/static overflow. ASan catches these too.
// ---------------------------------------------------------------------
// Again: the linker may place two separate globals anywhere. Putting
// them in one struct guarantees that overrunning `table` reaches
// `sentinel`, which is what we want to demonstrate.
static struct GlobalBlock {
    int table[8];
    int sentinel;
} g_block = { { 0 }, 0x5A5A5A5A };

void fill_table(int count)
{
    for (int i = 0; i < count; ++i) {
        g_block.table[i] = i * i;    // BUG when count > 8
    }
}

int main(int argc, char** argv)
{
    (void)argv;
    std::cout << "=== CASE 1: stack buffer overflow ===\n";
    parse_header_line("Host:example.com");                 // fits
    parse_header_line("X-Very-Long-Header-Name:value");    // key is 23 bytes

    std::cout << "\n=== CASE 2: heap buffer overflow (off by one) ===\n";
    char* a = duplicate_string_bad("hello");
    char* b = duplicate_string_bad("a somewhat longer string");
    std::cout << "  a='" << a << "'\n  b='" << b << "'\n";
    // The delete below may itself abort with "free(): invalid next size"
    // or "corrupted size vs. prev_size" - a crash whose stack points at
    // delete, not at the overflow. THAT is the lesson.
    delete[] a;
    delete[] b;

    std::cout << "\n=== CASE 3: reading past the end ===\n";
    int data[4] = { 10, 20, 30, 40 };
    std::cout << "  sum_window(data,4,4) = " << sum_window(data, 4, 4)
              << "   (correct: 100)\n";
    std::cout << "  sum_window(data,4,8) = " << sum_window(data, 4, 8)
              << "   (reads 4 ints of junk)\n";

    std::cout << "\n=== CASE 4: global array overflow ===\n";
    std::cout << "  sentinel before = 0x" << std::hex << g_block.sentinel
              << std::dec << '\n';
    fill_table(8 + argc);        // argc is 1, so 9: one too many
    std::cout << "  sentinel after  = 0x" << std::hex << g_block.sentinel
              << std::dec
              << (g_block.sentinel == 0x5A5A5A5A ? "  (intact)"
                                           : "  *** CLOBBERED ***")
              << '\n';

    std::cout << "\nNow run the _san build. See README.\n";
    return 0;
}
