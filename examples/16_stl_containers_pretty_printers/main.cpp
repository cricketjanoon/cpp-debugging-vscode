// =====================================================================
//  EXAMPLE 16 - Inspecting STL containers, and GDB pretty-printers
// =====================================================================
//
//  THE PROBLEM
//  -----------
//  A std::map<std::string,int> is a red-black tree of nodes containing
//  pointers, colours and embedded std::strings whose own layout depends
//  on the small-string optimisation. Without help, a debugger shows you
//  this:
//
//    m = {_M_t = {_M_impl = {<std::allocator<...>> = {...},
//         _M_key_compare = {...}, _M_header = {_M_color = std::_S_red,
//         _M_parent = 0x41eeb0, _M_left = 0x41ee90, ...}, _M_node_count = 3}}}
//
//  ...which is true, useless, and actively hostile.
//
//  THE SOLUTION: PRETTY-PRINTERS
//  GDB embeds a Python interpreter. libstdc++ ships Python classes that
//  know how to walk its own data structures. When loaded, the same
//  variable prints as:
//
//    m = std::map with 3 elements = {["errors"] = 0, ["hits"] = 17,
//                                    ["misses"] = 3}
//
//  This tutorial's launch.json turns them on with:
//        "setupCommands": [{ "text": "-enable-pretty-printing" }]
//  Keep that line in every C++ launch configuration you ever write.
//
//  HOW TO CHECK THEY ARE WORKING
//      -exec info pretty-printer
//  You should see a long list under libstdc++-v6 including std::vector,
//  std::map, std::shared_ptr and friends. If you only see "builtin",
//  see the README's troubleshooting section.
//
//  THE ESCAPE HATCH: raw mode.
//  Sometimes you NEED the internals - debugging the container itself,
//  or a corrupted tree where the printer crashes or lies.
//      -exec p /r m            print raw, no pretty-printer
//      -exec set print pretty on     (struct layout, different setting!)
//
//  NOTE the two confusingly-similar settings:
//      set print pretty on      -> multi-line struct layout
//      -enable-pretty-printing  -> the Python type printers
//  You want both.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <deque>
#include <list>
#include <map>
#include <set>
#include <unordered_map>
#include <array>
#include <tuple>
#include <memory>
#include <optional>
#include <variant>
#include <queue>
#include <stack>
#include <bitset>
#include <complex>

struct Employee {
    int          id;
    std::string  name;
    std::string  department;
    double       salary;
    std::vector<std::string> skills;
};

std::ostream& operator<<(std::ostream& os, const Employee& e)
{
    return os << "#" << e.id << " " << e.name << " (" << e.department << ")";
}

int main()
{
    // ---- sequence containers ----------------------------------------
    std::vector<int>            vi{ 3, 1, 4, 1, 5, 9, 2, 6 };
    std::vector<std::string>    vs{ "alpha", "beta", "gamma" };
    std::vector<bool>           vb{ true, false, true, true };  // special!
    std::array<double, 4>       arr{ 1.5, 2.5, 3.5, 4.5 };
    std::deque<int>             dq{ 10, 20, 30 };
    std::list<std::string>      ls{ "first", "second", "third" };

    // ---- associative containers --------------------------------------
    std::map<std::string, int>              m{ {"hits",17}, {"misses",3}, {"errors",0} };
    std::multimap<int, std::string>         mm{ {1,"a"}, {1,"b"}, {2,"c"} };
    std::set<int>                           s{ 5, 3, 9, 1 };
    std::unordered_map<std::string, double> um{ {"pi",3.14159}, {"e",2.71828} };

    // ---- adaptors (these hide their container) ------------------------
    std::queue<int>          q;
    for (int x : { 1, 2, 3 }) q.push(x);
    std::stack<std::string>  st;
    for (const char* x : { "bottom", "middle", "top" }) st.push(x);
    std::priority_queue<int> pq;
    for (int x : { 4, 9, 2, 7 }) pq.push(x);

    // ---- smart pointers and wrappers -----------------------------------
    auto up  = std::make_unique<Employee>(
                 Employee{ 1, "Ada", "Engineering", 120000.0, {"C++","Math"} });
    auto sp  = std::make_shared<std::string>("shared text");
    auto sp2 = sp;                                  // use_count becomes 2
    std::weak_ptr<std::string> wp = sp;

    std::optional<int>                  opt_set{ 42 };
    std::optional<int>                  opt_empty;
    std::variant<int, std::string, double> var{ std::string("I am a string") };
    std::tuple<int, std::string, double>   tup{ 7, "seven", 7.0 };
    std::pair<std::string, int>            pr{ "key", 99 };

    // ---- bit and numeric types -----------------------------------------
    std::bitset<16>        bits(0xA53C);
    std::complex<double>   cx(3.0, -4.0);

    // ---- nested, which is where printers really earn their keep --------
    std::map<std::string, std::vector<Employee>> org{
        { "Engineering", {
            { 1, "Ada",   "Engineering", 120000.0, { "C++", "Math" } },
            { 2, "Linus", "Engineering", 115000.0, { "C", "Git" } } } },
        { "Design", {
            { 3, "Zaha",  "Design", 110000.0, { "CAD", "Sketch" } } } },
    };

    std::vector<std::map<std::string, std::vector<int>>> deeply_nested{
        { { "a", { 1, 2, 3 } }, { "b", { 4, 5 } } },
        { { "c", { 6 } } },
    };

    // =================================================================
    //  <<< BREAKPOINT >>> on the next line.
    //
    //  Now go to the README and work through the inspection exercises.
    //  Expand everything in the VARIABLES panel. Then try the raw views
    //  in the DEBUG CONSOLE and appreciate the difference.
    // =================================================================
    std::cout << "stopped for inspection\n";

    // Keep everything alive and used so nothing is optimised away.
    std::cout << vi.size() << vs.size() << vb.size() << arr.size()
              << dq.size() << ls.size() << m.size() << mm.size()
              << s.size() << um.size() << q.size() << st.size()
              << pq.size() << org.size() << deeply_nested.size()
              << (up ? up->name : "") << *sp << sp.use_count()
              << wp.use_count() << opt_set.value_or(-1)
              << opt_empty.value_or(-1) << var.index()
              << std::get<0>(tup) << pr.second << bits.count()
              << cx.real() << '\n';
    return 0;
}
