// =====================================================================
//  EXAMPLE 04 - The WATCH panel, expressions, and value formatting
// =====================================================================
//
//  THE VARIABLES PANEL SHOWS WHAT IS IN SCOPE.
//  THE WATCH PANEL SHOWS WHAT YOU ASK FOR.
//
//  A watch expression is re-evaluated at every stop, in the frame you
//  currently have selected in the CALL STACK. It is not limited to
//  variable names: GDB evaluates almost any C++ expression you give it,
//  including arithmetic, comparisons, dereferences, casts, member
//  access, array indexing, and even function calls.
//
//  Things you will do constantly once you know how:
//
//    *ptr                  dereference a pointer
//    arr[i]                index with a live loop variable
//    buf,x                 show in hexadecimal (VS Code format suffix)
//    *data@16              treat `data` as an array of 16 elements  (gdb)
//    (int)flags            cast
//    obj.member.sub        drill in
//    a > b                 a true/false sanity check that updates live
//    v.size()              call a method (yes, really - it runs it)
//    checksum(p, n)        call YOUR function on the current data
//
//  CALLING FUNCTIONS FROM A WATCH IS A LOADED GUN.
//  GDB genuinely executes it inside your process, on the real data, on
//  the current thread. If the function mutates state, your program is
//  now different because you looked at it. If it deadlocks, your debug
//  session hangs. Use it on pure functions - formatters, validators,
//  checksums - and you have a superpower. Use it on `flush_to_disk()`
//  and you have an incident.
//
//  SPECIAL NAMES AND SYNTAX WORTH KNOWING
//    $rsp, $rbp, $rip      registers (x86-64)
//    $1, $2                previous results in the DEBUG CONSOLE
//    $_siginfo             details of the signal that stopped you
//    'file.cpp'::global    disambiguate a global in another file
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include <cstring>

// A pure helper, safe to call from a watch expression.
std::uint32_t fnv1a(const void* data, std::size_t len)
{
    const unsigned char* p = static_cast<const unsigned char*>(data);
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

// A NOT-pure helper. Calling this from a watch expression changes the
// program. Try it once, deliberately, so you understand the hazard.
int g_side_effect_counter = 0;
int bump_counter()
{
    return ++g_side_effect_counter;
}

struct Pixel {
    std::uint8_t r, g, b, a;
};

struct Header {
    char          magic[4];
    std::uint16_t version;
    std::uint16_t flags;
    std::uint32_t payload_len;
};

int main()
{
    // ---- 1. Scalars in different bases --------------------------------
    std::uint16_t flags  = 0b1010'0000'0011'0101;   // 0xA035
    std::int32_t  signed_v   = -1;
    std::uint32_t unsigned_v = 4294967295u;         // same bits as -1

    // ---- 2. A raw buffer ----------------------------------------------
    unsigned char packet[32];
    std::memset(packet, 0, sizeof packet);
    std::memcpy(packet, "PKT\x01", 4);
    for (int i = 4; i < 32; ++i) packet[i] = static_cast<unsigned char>(i * 7);

    // ---- 3. A struct overlaid on bytes (very common in systems code) --
    Header hdr{};
    std::memcpy(hdr.magic, "PKT1", 4);
    hdr.version     = 2;
    hdr.flags       = 0x0005;
    hdr.payload_len = 1024;

    // ---- 4. Containers -------------------------------------------------
    std::vector<Pixel> image(8);
    for (int i = 0; i < 8; ++i)
        image[i] = Pixel{ static_cast<std::uint8_t>(i * 30),
                          static_cast<std::uint8_t>(255 - i * 10),
                          64, 255 };

    std::map<std::string, int> counters{
        {"hits", 17}, {"misses", 3}, {"errors", 0}
    };

    // ---- 5. A pointer into the middle of something ---------------------
    const Pixel* cursor = image.data() + 3;

    // =================================================================
    //  <<< BREAKPOINT >>> on the next line, then work through the
    //  README's watch-expression list. Everything above is in scope.
    // =================================================================
    std::uint32_t checksum = fnv1a(packet, sizeof packet);

    // A loop so you can watch an expression change on every stop.
    std::int64_t running = 0;
    for (int i = 0; i < 8; ++i) {
        // <<< BREAKPOINT >>> here as well.
        // Add these to WATCH and step with F5/F10:
        //     i
        //     image[i]
        //     image[i].r + image[i].g
        //     running
        //     running / (i + 1)
        //     (double)running / (i + 1)      <- note the difference!
        running += image[i].r;
    }

    std::cout << "checksum = 0x" << std::hex << checksum << std::dec << '\n'
              << "running  = " << running << '\n'
              << "flags    = " << flags << '\n'
              << "signed_v = " << signed_v
              << "  unsigned_v = " << unsigned_v << '\n'
              << "hdr.payload_len = " << hdr.payload_len << '\n'
              << "counters[hits]  = " << counters["hits"] << '\n'
              << "cursor->r = " << int(cursor->r) << '\n'
              << "side effect counter = " << g_side_effect_counter
              << "  (non-zero means you called bump_counter() from a watch)\n";

    return 0;
}
