// =====================================================================
//  EXAMPLE 02 - Stepping, and reading the call stack
// =====================================================================
//
//  WHAT IS A CALL STACK?
//  ---------------------
//  Each thread owns a block of memory called its stack (typically 8 MB
//  on Linux - check with `ulimit -s`). Every time you call a function,
//  the CPU pushes a "stack frame" onto it containing:
//      - the return address (where to resume in the caller)
//      - the saved frame pointer of the caller
//      - that function's parameters and local variables
//  When the function returns, its frame is popped. That is all.
//
//  The CALL STACK panel is simply that chain, newest frame on top. It
//  answers the question beginners ask most often: "how did I even get
//  here?" - especially inside a function called from twenty places.
//
//  CLICKING A FRAME is the part people miss. Click any row in the CALL
//  STACK panel and the VARIABLES panel switches to *that* frame's
//  locals, and the editor jumps to *that* frame's line. You are time-
//  travelling up the chain of callers without restarting anything.
//
//  THE FOUR MOVEMENTS
//  ------------------
//    F10  Step Over  - run the whole line; do not descend into calls
//    F11  Step Into  - descend into the call on this line
//    Shift+F11 Step Out - run until the current function returns
//    Ctrl+F10 Run to Cursor - one-shot breakpoint at the cursor
//
//  Rule of thumb from twenty years of doing this: step OVER by default.
//  Step INTO only when you have a reason to suspect the callee. Most
//  wasted debugging time is spent single-stepping through code that was
//  never broken.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <stdexcept>

// A deliberately layered call chain so the stack has something to show.
// Imagine it as: HTTP handler -> parser -> field extractor -> converter.

int to_int(const std::string& token)
{
    // <<< STOP HERE >>> Set a breakpoint on the next line.
    //
    // When you stop, look at the CALL STACK panel. You should see
    // roughly:
    //      to_int(const std::string&)              <- you are here
    //      extract_field(...)
    //      parse_record(...)
    //      handle_request(...)
    //      main()
    //
    // Click `parse_record`. The VARIABLES panel changes completely:
    // you now see parse_record's locals, not to_int's. Click back.
    // Nothing about the program changed - you only changed which frame
    // you are looking through.
    return std::stoi(token);
}

std::string extract_field(const std::vector<std::string>& fields, size_t index)
{
    if (index >= fields.size()) {
        throw std::out_of_range("field index " + std::to_string(index) +
                                " but record has only " +
                                std::to_string(fields.size()) + " fields");
    }
    return fields[index];
}

std::vector<std::string> split(const std::string& line, char sep)
{
    std::vector<std::string> out;
    std::string current;
    for (char c : line) {
        if (c == sep) {
            out.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    out.push_back(current);
    return out;
}

struct Record {
    std::string name;
    int         age;
    int         score;
};

Record parse_record(const std::string& line)
{
    // STEP-OVER DRILL:
    //   Put a breakpoint on the next line, then press F10 four times.
    //   You never leave this function, even though `split` runs a whole
    //   loop internally. That is Step Over.
    std::vector<std::string> fields = split(line, ',');

    Record r;
    r.name  = extract_field(fields, 0);

    // STEP-INTO DRILL:
    //   With the yellow line on the next line, press F11 instead.
    //   You land inside extract_field. Press Shift+F11 (Step Out) and
    //   you pop straight back here with the return value already
    //   applied. Step Out is the fastest way to escape a function you
    //   entered by accident.
    r.age   = to_int(extract_field(fields, 1));

    r.score = to_int(extract_field(fields, 2));
    return r;
}

double handle_request(const std::vector<std::string>& batch)
{
    int total_score = 0;
    int count = 0;

    for (const std::string& line : batch) {
        Record r = parse_record(line);
        total_score += r.score;
        ++count;
        std::cout << "parsed: " << r.name << " age=" << r.age
                  << " score=" << r.score << '\n';
    }

    // RUN-TO-CURSOR DRILL:
    //   While stopped anywhere inside the loop above, right-click the
    //   next line and choose "Run to Cursor" (Ctrl+F10). The remaining
    //   iterations run at full speed and you stop exactly here. No
    //   breakpoint was created and none needs cleaning up afterwards.
    return count ? static_cast<double>(total_score) / count : 0.0;
}

int main()
{
    std::vector<std::string> batch = {
        "alice,34,91",
        "bob,41,78",
        "carol,29,88",
        // This one is malformed: only two fields. It will throw from
        // deep inside the call chain. See README for the "break on
        // throw" trick that catches it with the full stack intact.
        "dave,55",
    };

    try {
        double avg = handle_request(batch);
        std::cout << "average score: " << avg << '\n';
    } catch (const std::exception& e) {
        // By the time you are HERE, the stack has already been unwound.
        // All the frames that knew what went wrong are gone. This is
        // exactly why catching the exception at the throw site matters -
        // see example 21.
        std::cout << "FAILED: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
