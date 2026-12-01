// =====================================================================
//  EXAMPLE 30 - The DEBUG CONSOLE: GDB power tools inside VS Code
// =====================================================================
//
//  THE GUI IS A THIN LAYER OVER GDB
//  --------------------------------
//  Every button in VS Code's debug toolbar sends a GDB/MI command. The
//  DEBUG CONSOLE lets you send commands yourself, with the `-exec`
//  prefix:
//
//      -exec info threads
//      -exec p my_variable
//      -exec x/16xb buffer
//
//  GDB has roughly 1,500 commands. The GUI surfaces about fifteen. The
//  gap is where the hard problems get solved.
//
//  This example is a reference you keep open while debugging, plus a
//  program with enough variety to practise on.
//
//  THE SINGLE BIGGEST PRODUCTIVITY WIN IN THIS FILE: ~/.gdbinit
//  Settings you put there apply to every debug session, forever, in
//  every project. See the README for a starter file worth copying.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <thread>
#include <mutex>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cmath>

// ---------------------------------------------------------------------
//  Global state - something to inspect, watch and modify.
// ---------------------------------------------------------------------
struct Matrix {
    int rows, cols;
    std::vector<double> data;

    Matrix(int r, int c) : rows(r), cols(c), data(r * c, 0.0) {}
    double&       at(int r, int c)       { return data[r * cols + c]; }
    const double& at(int r, int c) const { return data[r * cols + c]; }
};

struct Packet {
    std::uint8_t  version;
    std::uint8_t  flags;
    std::uint16_t length;
    std::uint32_t crc;
    char          payload[24];
};

static int                          g_tick = 0;
static std::map<std::string, int>   g_registry{
    { "alpha", 1 }, { "beta", 2 }, { "gamma", 3 } };

// A function you can CALL from the debugger: -exec call describe(42)
// extern "C" keeps the symbol name unmangled and easy to type.
extern "C" const char* describe(int code)
{
    static char buf[64];
    std::snprintf(buf, sizeof buf, "code %d is %s", code,
                  code % 2 ? "odd" : "even");
    return buf;
}

// A pure helper, safe to call from a watch expression.
static double matrix_trace(const Matrix& m)
{
    double t = 0.0;
    for (int i = 0; i < std::min(m.rows, m.cols); ++i) t += m.at(i, i);
    return t;
}

// ---------------------------------------------------------------------
//  Something with a loop and some nesting, for stepping practice.
// ---------------------------------------------------------------------
static double compute_determinant_2x2(const Matrix& m)
{
    return m.at(0,0) * m.at(1,1) - m.at(0,1) * m.at(1,0);
}

static Matrix multiply(const Matrix& a, const Matrix& b)
{
    Matrix out(a.rows, b.cols);
    for (int i = 0; i < a.rows; ++i)
        for (int j = 0; j < b.cols; ++j) {
            double sum = 0.0;
            for (int k = 0; k < a.cols; ++k)
                sum += a.at(i, k) * b.at(k, j);
            // <<< PRACTICE BREAKPOINT >>> Try a conditional here:
            //     i == 1 && j == 2
            // and the commands in the README's "navigation" section.
            out.at(i, j) = sum;
        }
    return out;
}

// ---------------------------------------------------------------------
//  Threads, for the thread commands.
// ---------------------------------------------------------------------
static std::mutex g_log_mutex;
static void background_worker(int id, int iterations)
{
    for (int i = 0; i < iterations; ++i) {
        {
            std::lock_guard<std::mutex> lock(g_log_mutex);
            g_tick += id;        // each worker contributes its own id
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

int main()
{
    // ---- data to inspect -------------------------------------------
    Matrix a(3, 3), b(3, 3);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            a.at(i, j) = (i + 1) * (j + 2);
            b.at(i, j) = (i == j) ? 2.0 : 0.5;
        }

    Packet pkt{};
    pkt.version = 2;
    pkt.flags   = 0b1010'0101;
    pkt.length  = 300;
    pkt.crc     = 0xDEADBEEF;
    std::strncpy(pkt.payload, "hello from the payload", sizeof pkt.payload - 1);

    std::vector<int>                       numbers{ 5, 3, 9, 1, 7, 2, 8 };
    std::vector<std::string>               names{ "zeta", "alpha", "mu" };
    std::map<std::string, std::vector<int>> groups{
        { "evens", { 2, 4, 6, 8 } },
        { "odds",  { 1, 3, 5, 7 } },
    };
    auto owned  = std::make_unique<Matrix>(2, 2);
    auto shared = std::make_shared<std::string>("shared payload");
    auto alias  = shared;

    const char*  c_string  = "a plain C string";
    char         buffer[32];
    std::memset(buffer, 0xAB, sizeof buffer);
    std::strcpy(buffer, "buffer contents");

    double       pi    = 3.14159265358979;
    float        small = 0.1f;
    std::uint64_t mask = 0xFF00FF00FF00FF00ULL;
    int*          null_ptr = nullptr;

    // ---- threads ---------------------------------------------------
    std::vector<std::thread> workers;
    for (int i = 1; i <= 3; ++i) workers.emplace_back(background_worker, i, 50);

    // =================================================================
    //  <<< MAIN BREAKPOINT >>> on the next line.
    //  Everything above is in scope. Work through the README's command
    //  reference from here.
    // =================================================================
    std::cout << "stopped - try the commands in README.md\n";

    Matrix c = multiply(a, b);

    std::cout << "trace(a)   = " << matrix_trace(a) << '\n';
    std::cout << "trace(c)   = " << matrix_trace(c) << '\n';
    std::cout << "det2x2(a)  = " << compute_determinant_2x2(a) << '\n';
    std::cout << "describe(7)= " << describe(7) << '\n';
    std::cout << "pi=" << pi << " small=" << small
              << " mask=0x" << std::hex << mask << std::dec << '\n';
    std::cout << "names[0]=" << names[0]
              << " groups[\"evens\"].size()=" << groups["evens"].size()
              << " shared.use_count()=" << shared.use_count() << '\n';
    std::cout << "c_string=" << c_string << " buffer=" << buffer << '\n';
    std::cout << "null_ptr=" << static_cast<void*>(null_ptr) << '\n';
    std::cout << "registry size=" << g_registry.size() << '\n';

    for (auto& t : workers) t.join();
    std::cout << "g_tick = " << g_tick << '\n';
    return 0;
}
