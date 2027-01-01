#include "certrules.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

#include "shell.hpp"

namespace blit {

const std::vector<CertRule>& cert_rules() {
    static const std::vector<CertRule> r = {
        // ---- C
        {"PRE30-C", "No universal character name made by joining tokens"},
        {"PRE31-C", "No side effects in the arguments of an unsafe macro"},
        {"PRE32-C", "No preprocessor directives inside a macro's arguments"},
        {"DCL30-C", "Nothing kept that points to a variable past its lifetime"},
        {"DCL31-C", "Everything declared before it is used"},
        {"DCL36-C", "One linkage for a name, never two"},
        {"DCL37-C", "No name that is reserved declared or defined"},
        {"DCL38-C", "A flexible array member written as the standard has it"},
        {"DCL39-C", "No padding bytes given across a trust boundary"},
        {"DCL40-C", "One function or object declared the same way everywhere"},
        {"DCL41-C", "No variable declared in a switch before its first case"},
        {"EXP30-C", "No reliance on the order in which side effects happen"},
        {"EXP32-C", "No volatile object reached through a plain pointer"},
        {"EXP33-C", "No uninitialized memory read"},
        {"EXP34-C", "No null pointer dereferenced"},
        {"EXP35-C", "No object of temporary lifetime modified"},
        {"EXP36-C", "No pointer cast to a type aligned more strictly"},
        {"EXP37-C", "Functions called with the number and types of arguments they take"},
        {"EXP39-C", "No variable accessed through a pointer of an incompatible type"},
        {"EXP40-C", "No constant object modified"},
        {"EXP42-C", "No padding bytes compared"},
        {"EXP43-C", "No undefined behaviour from restrict pointers (overlapping objects)"},
        {"EXP44-C", "No side effects in the operand of sizeof, _Alignof or _Generic"},
        {"EXP45-C", "No assignment in a condition"},
        {"EXP46-C", "No bitwise operator on a true or false value"},
        {"EXP47-C", "va_arg not called with a type that does not match"},
        {"INT30-C", "No unsigned arithmetic that wraps"},
        {"INT31-C", "No integer conversion that loses or changes the value"},
        {"INT32-C", "No signed integer overflow"},
        {"INT33-C", "No division or remainder by zero"},
        {"INT34-C", "No shift by a negative count or by the width or more"},
        {"INT35-C", "An integer's precision used, not its size"},
        {"INT36-C", "Pointers and integers converted only as is defined"},
        {"FLP30-C", "No floating-point loop counter"},
        {"FLP32-C", "Math functions kept from domain and range errors, or these detected"},
        {"FLP34-C", "Floating-point conversions within the new type's range"},
        {"FLP36-C", "Precision kept when an integer becomes floating-point"},
        {"FLP37-C", "Floating-point values not compared by their bytes"},
        {"ARR30-C", "No pointer or subscript formed or used out of bounds"},
        {"ARR32-C", "A variable-length array's size in a valid range"},
        {"ARR36-C", "No two pointers subtracted or compared that are of different arrays"},
        {"ARR37-C", "No integer added to a pointer to what is not an array"},
        {"ARR38-C", "Library functions given no pointer or size that is out of bounds"},
        {"ARR39-C", "No scaled integer added to a pointer"},
        {"STR30-C", "No string literal modified"},
        {"STR31-C", "Room for a string's characters and its terminator"},
        {"STR32-C", "Library functions given only terminated strings"},
        {"STR34-C", "Characters cast to unsigned char before a larger integer type"},
        {"STR37-C", "Character functions given values an unsigned char can hold, or EOF"},
        {"STR38-C", "Narrow and wide strings and their functions not mixed"},
        {"MEM30-C", "No freed memory accessed or freed again"},
        {"MEM31-C", "Allocated memory freed when it is no longer needed"},
        {"MEM33-C", "Structures with a flexible array member allocated and copied dynamically"},
        {"MEM34-C", "Only memory that was allocated dynamically freed"},
        {"MEM35-C", "Enough memory allocated for the object"},
        {"MEM36-C", "Alignment not changed by realloc"},
        {"FIO30-C", "No format string a user has a hand in"},
        {"FIO32-C", "File operations not done on devices"},
        {"FIO34-C", "A character read told apart from EOF or WEOF"},
        {"FIO37-C", "fgets not taken to have read a nonempty string"},
        {"FIO38-C", "No FILE object copied"},
        {"FIO39-C", "A stream positioned between output and input"},
        {"FIO40-C", "Strings reset when fgets or fgetws fails"},
        {"FIO41-C", "getc and putc given no stream argument with side effects"},
        {"FIO42-C", "Files closed when no longer needed"},
        {"FIO44-C", "fsetpos given only what fgetpos returned"},
        {"FIO45-C", "No race between a file's check and its use"},
        {"FIO46-C", "No closed file accessed"},
        {"FIO47-C", "Format strings valid, and of the arguments' types"},
        {"ENV30-C", "Nothing modified that getenv and its like return"},
        {"ENV31-C", "No environment pointer relied on after a call that may change it"},
        {"ENV32-C", "Exit handlers all return"},
        {"ENV33-C", "No system() called"},
        {"ENV34-C", "No pointer kept from getenv and its like after another call"},
        {"SIG30-C", "Only async-signal-safe functions called in signal handlers"},
        {"SIG31-C", "No shared objects accessed in signal handlers"},
        {"SIG34-C", "signal() not called in an interruptible signal handler"},
        {"SIG35-C", "No return from a handler of a computational exception"},
        {"ERR30-C", "errno set to zero before, and read only after a failure"},
        {"ERR32-C", "No reliance on an indeterminate errno"},
        {"ERR33-C", "Library functions' errors detected and handled"},
        {"ERR34-C", "Errors detected when a string becomes a number"},
        {"CON30-C", "Thread-specific storage cleaned up"},
        {"CON31-C", "No mutex destroyed while it is locked"},
        {"CON32-C", "No data races on bit-fields next to each other"},
        {"CON33-C", "No races through library functions that are not thread-safe"},
        {"CON34-C", "Objects shared between threads with lifetimes that last"},
        {"CON35-C", "Locks taken in one order, so that there is no deadlock"},
        {"CON36-C", "Waits that can wake for nothing put in a loop"},
        {"CON37-C", "signal() not called in a program of several threads"},
        {"CON38-C", "Condition variables signalled so that every thread gets on"},
        {"CON39-C", "No thread joined or detached twice"},
        {"CON40-C", "An atomic variable read once in an expression"},
        {"CON41-C", "Functions that can fail for nothing put in a loop"},
        {"CON43-C", "No data races in code of several threads"},
        {"MSC30-C", "No rand() for pseudorandom numbers"},
        {"MSC32-C", "Random number generators seeded properly"},
        {"MSC33-C", "asctime() given no invalid data"},
        {"MSC37-C", "Control never reaching the end of a function that returns a value"},
        {"MSC38-C", "Nothing that may only be a macro treated as an object"},
        {"MSC39-C", "va_arg not called on a va_list whose value is indeterminate"},
        {"MSC40-C", "No constraint of the standard violated"},
        {"MSC41-C", "No secrets in the source"},
        {"POS30-C", "readlink's result terminated"},
        {"POS34-C", "putenv given no pointer to an automatic variable"},
        {"POS35-C", "No race while checking for a symbolic link"},
        {"POS36-C", "Privileges given up in the right order"},
        {"POS37-C", "Giving up privileges checked to have worked"},
        {"POS38-C", "No races over files after fork"},
        {"POS39-C", "The right byte order between systems"},
        {"POS44-C", "Threads not ended by signals"},
        {"POS47-C", "No threads that can be cancelled at any moment"},
        {"POS48-C", "No other thread's POSIX mutex unlocked or destroyed"},
        {"POS49-C", "Data for several threads not visible to only some of them"},
        {"POS50-C", "Objects shared between POSIX threads with lifetimes that last"},
        {"POS51-C", "No deadlock with POSIX threads: locks taken in one order"},
        {"POS52-C", "No operation that can block while a lock is held"},
        {"POS53-C", "One mutex for the waits on one condition variable"},
        {"POS54-C", "POSIX functions' errors detected and handled"},
        // ---- C++
        {"DCL50-CPP", "No C-style variadic function defined"},
        {"DCL51-CPP", "No reserved name declared or defined"},
        {"DCL52-CPP", "No reference type qualified with const or volatile"},
        {"DCL53-CPP", "No declaration that can be read as something else"},
        {"DCL54-CPP", "Allocation and deallocation functions overloaded in pairs"},
        {"DCL55-CPP", "No information leaked in padding across a trust boundary"},
        {"DCL56-CPP", "No cycles while static objects are initialized"},
        {"DCL57-CPP", "No exception out of a destructor or a deallocation function"},
        {"DCL58-CPP", "The standard namespaces not modified"},
        {"DCL59-CPP", "No unnamed namespace in a header"},
        {"DCL60-CPP", "The one-definition rule obeyed"},
        {"EXP50-CPP", "No reliance on the order of evaluation for side effects"},
        {"EXP51-CPP", "No array deleted through a pointer of the wrong type"},
        {"EXP52-CPP", "No side effects in operands that are not evaluated"},
        {"EXP53-CPP", "No uninitialized memory read"},
        {"EXP54-CPP", "No object accessed outside its lifetime"},
        {"EXP55-CPP", "No const or volatile object accessed through an unqualified type"},
        {"EXP56-CPP", "No function called with the wrong language linkage"},
        {"EXP57-CPP", "No pointer to an incomplete class cast or deleted"},
        {"EXP58-CPP", "va_start given an object of the right type"},
        {"EXP59-CPP", "offsetof() used on valid types and members"},
        {"EXP60-CPP", "No object of nonstandard layout passed across execution boundaries"},
        {"EXP61-CPP", "No lambda that outlives what it captures by reference"},
        {"EXP62-CPP", "No bits accessed that are not of the object's value"},
        {"EXP63-CPP", "No reliance on the value of a moved-from object"},
        {"INT50-CPP", "No cast to an enumeration value out of its range"},
        {"CTR50-CPP", "Container indices and iterators in their valid range"},
        {"CTR51-CPP", "Valid references, pointers and iterators into containers"},
        {"CTR52-CPP", "Library functions kept from overflowing"},
        {"CTR53-CPP", "Valid iterator ranges"},
        {"CTR54-CPP", "No iterators subtracted that are of different containers"},
        {"CTR55-CPP", "No arithmetic on an iterator that would leave its range"},
        {"CTR56-CPP", "No pointer arithmetic on polymorphic objects"},
        {"CTR57-CPP", "A valid ordering predicate"},
        {"CTR58-CPP", "No function object with changing state as a predicate"},
        {"STR50-CPP", "Room for a string's characters and its terminator"},
        {"STR51-CPP", "No std::string made from a null pointer"},
        {"STR52-CPP", "Valid references, pointers and iterators into a string"},
        {"STR53-CPP", "Element access in a string within its range"},
        {"MEM50-CPP", "No freed memory accessed"},
        {"MEM51-CPP", "Resources allocated dynamically freed in the right way"},
        {"MEM52-CPP", "Allocation errors detected and handled"},
        {"MEM53-CPP", "Objects constructed and destroyed where their memory is managed by hand"},
        {"MEM54-CPP", "Placement new given aligned storage that is large enough"},
        {"MEM55-CPP", "Replaced allocation functions doing what is required of them"},
        {"MEM56-CPP", "No pointer owned by two unrelated smart pointers"},
        {"MEM57-CPP", "No default operator new for over-aligned types"},
        {"FIO50-CPP", "A file stream positioned between input and output"},
        {"FIO51-CPP", "Files closed when no longer needed"},
        {"ERR50-CPP", "The program not ended abruptly"},
        {"ERR51-CPP", "Every exception handled"},
        {"ERR52-CPP", "No setjmp() or longjmp()"},
        {"ERR53-CPP", "No members read in a constructor's or destructor's function-try-block handler"},
        {"ERR54-CPP", "Handlers ordered from the most derived type to the least"},
        {"ERR55-CPP", "Exception specifications honoured"},
        {"ERR56-CPP", "Exception safety guaranteed"},
        {"ERR57-CPP", "No resources leaked while exceptions are handled"},
        {"ERR58-CPP", "Exceptions thrown before main() handled"},
        {"ERR59-CPP", "No exception thrown across execution boundaries"},
        {"ERR60-CPP", "Exception objects whose copy constructor cannot throw"},
        {"ERR61-CPP", "Exceptions caught by reference"},
        {"ERR62-CPP", "Errors detected when a string becomes a number"},
        {"OOP50-CPP", "No virtual functions called from constructors or destructors"},
        {"OOP51-CPP", "No derived objects sliced"},
        {"OOP52-CPP", "No polymorphic object deleted without a virtual destructor"},
        {"OOP53-CPP", "Member initializers in the order the members have"},
        {"OOP54-CPP", "Copy assignment that survives an object assigned to itself"},
        {"OOP55-CPP", "No member pointer used for a member that is not there"},
        {"OOP56-CPP", "Replaced handler functions doing what is required of them"},
        {"OOP57-CPP", "Special members and operators used, not the C library's byte functions"},
        {"OOP58-CPP", "Copying that does not change what is copied"},
        {"CON50-CPP", "No mutex destroyed while it is locked"},
        {"CON51-CPP", "Locks released when there are exceptions"},
        {"CON52-CPP", "No data races on bit-fields from several threads"},
        {"CON53-CPP", "Locks taken in one order, so that there is no deadlock"},
        {"CON54-CPP", "Waits that can wake for nothing put in a loop"},
        {"CON55-CPP", "Condition variables signalled so that every thread gets on"},
        {"CON56-CPP", "No mutex locked again by the thread that holds it"},
        {"MSC50-CPP", "No std::rand() for pseudorandom numbers"},
        {"MSC51-CPP", "Random number generators seeded properly"},
        {"MSC52-CPP", "Every way out of a function that returns a value returning one"},
        {"MSC53-CPP", "No return from a function declared [[noreturn]]"},
        {"MSC54-CPP", "A signal handler that is a plain old function"},
        // ---- found all the same
        {"DCL03-C", "A static assertion for the value of a constant expression", true},
        {"DCL16-C", "\"L\", not \"l\", for a long literal", true},
        {"INT09-C", "Enumeration constants with values of their own", true},
        {"MSC24-C", "No deprecated or obsolescent functions", true},
        {"ERR09-CPP", "Anonymous temporaries thrown, and caught by reference", true},
        {"OOP11-CPP", "Members and bases moved, not copied, by a move constructor", true},
    };
    return r;
}

const CertRule* cert_rule(std::string_view id) {
    static const std::map<std::string_view, const CertRule*> by = [] {
        std::map<std::string_view, const CertRule*> m;
        for (const CertRule& r : cert_rules()) m[r.id] = &r;
        return m;
    }();
    const auto i = by.find(id);
    return i == by.end() ? nullptr : i->second;
}

namespace {

// ------------------------------------------------ which check is of which rule

// A check of a tool's (a * at its end: any that goes on from there), a word
// of its message where it says several things ("": all it says), and the
// rule it is of in C and in C++ ("" in C++: C's; "" in C: none).
struct CheckOf {
    const char* check;
    const char* says;
    const char* c;
    const char* cpp;
};

// clang-tidy's cert-* checks carry their rules in their names; these are
// its others, the static analyzer's and the compiler's warnings.
constexpr CheckOf kTidy[] = {
    {"clang-analyzer-unix.Malloc", "leak", "MEM31-C", "MEM51-CPP"},
    {"clang-analyzer-unix.Malloc", "after it is", "MEM30-C", "MEM50-CPP"},
    {"clang-analyzer-unix.Malloc", "free released", "MEM30-C", "MEM51-CPP"},
    {"clang-analyzer-unix.Malloc", "", "MEM34-C", "MEM51-CPP"},
    {"clang-analyzer-cplusplus.NewDelete", "after it is", "", "MEM50-CPP"},
    {"clang-analyzer-cplusplus.NewDelete", "", "", "MEM51-CPP"},
    {"clang-analyzer-cplusplus.NewDeleteLeaks", "", "", "MEM51-CPP"},
    {"clang-analyzer-cplusplus.PlacementNew", "", "", "MEM54-CPP"},
    {"clang-analyzer-unix.MismatchedDeallocator", "", "MEM34-C", "MEM51-CPP"},
    {"clang-analyzer-unix.MallocSizeof", "", "MEM35-C", ""},
    {"clang-diagnostic-alloc-size", "", "MEM35-C", ""},
    {"clang-diagnostic-free-nonheap-object", "", "MEM34-C", "MEM51-CPP"},
    {"clang-analyzer-core.NullDereference", "", "EXP34-C", ""},
    {"clang-analyzer-core.NonNullParamChecker", "", "EXP34-C", ""},
    {"clang-analyzer-unix.cstring.NullArg", "", "EXP34-C", ""},
    {"clang-analyzer-core.CallAndMessage", "null", "EXP34-C", ""},
    {"clang-analyzer-core.CallAndMessage", "uninitialized", "EXP33-C", "EXP53-CPP"},
    {"clang-analyzer-core.uninitialized.*", "", "EXP33-C", "EXP53-CPP"},
    {"clang-analyzer-core.UndefinedBinaryOperatorResult", "", "EXP33-C", "EXP53-CPP"},
    {"clang-diagnostic-uninitialized", "", "EXP33-C", "EXP53-CPP"},
    {"clang-analyzer-core.DivideZero", "", "INT33-C", ""},
    {"clang-analyzer-core.BitwiseShift", "", "INT34-C", ""},
    {"clang-diagnostic-shift-count-*", "", "INT34-C", ""},
    {"clang-analyzer-core.StackAddressEscape", "", "DCL30-C", "EXP54-CPP"},
    {"clang-diagnostic-return-stack-address", "", "DCL30-C", "EXP54-CPP"},
    {"clang-diagnostic-dangling*", "", "", "EXP54-CPP"},
    {"clang-analyzer-core.VLASize", "", "ARR32-C", ""},
    {"clang-analyzer-security.ArrayBound", "", "ARR30-C", "CTR50-CPP"},
    {"clang-diagnostic-array-bounds", "", "ARR30-C", "CTR50-CPP"},
    {"clang-analyzer-security.PointerSub", "", "ARR36-C", "CTR54-CPP"},
    {"clang-analyzer-security.FloatLoopCounter", "", "FLP30-C", ""},
    {"clang-analyzer-security.cert.env.InvalidPtr", "", "ENV34-C", ""},
    {"clang-analyzer-security.PutenvStackArray", "", "POS34-C", ""},
    {"clang-analyzer-security.SetgidSetuidOrder", "", "POS36-C", ""},
    {"clang-analyzer-security.insecureAPI.UncheckedReturn", "", "POS37-C", ""},
    {"clang-analyzer-security.VAList", "", "MSC39-C", ""},
    {"clang-analyzer-valist.Uninitialized", "", "MSC39-C", ""},
    {"clang-analyzer-security.insecureAPI.strcpy", "", "STR31-C", "STR50-CPP"},
    {"clang-analyzer-security.insecureAPI.gets", "", "STR31-C", "STR50-CPP"},
    {"clang-analyzer-unix.cstring.BadSizeArg", "", "STR31-C", "STR50-CPP"},
    {"bugprone-not-null-terminated-result", "", "STR32-C", "STR50-CPP"},
    {"clang-analyzer-cplusplus.StringChecker", "", "", "STR51-CPP"},
    {"clang-analyzer-cplusplus.InnerPointer", "", "", "STR52-CPP"},
    {"clang-analyzer-unix.StdCLibraryFunctions", "unsigned char value or EOF", "STR37-C", ""},
    {"clang-analyzer-unix.Errno", "", "ERR30-C", ""},
    {"clang-analyzer-unix.Stream", "never closed", "FIO42-C", "FIO51-CPP"},
    {"clang-analyzer-unix.Stream", "already closed", "FIO46-C", ""},
    {"bugprone-assert-side-effect", "", "PRE31-C", ""},
    {"bugprone-macro-repeated-side-effects", "", "PRE31-C", ""},
    {"clang-diagnostic-unsequenced", "", "EXP30-C", "EXP50-CPP"},
    {"clang-diagnostic-unevaluated-expression", "", "EXP44-C", "EXP52-CPP"},
    {"clang-diagnostic-implicit-function-declaration", "", "DCL31-C", ""},
    {"clang-diagnostic-format-security", "", "FIO30-C", ""},
    {"clang-diagnostic-format", "", "FIO47-C", ""},
    {"clang-diagnostic-format-*", "", "FIO47-C", ""},
    {"clang-diagnostic-return-type", "", "MSC37-C", "MSC52-CPP"},
    {"clang-diagnostic-invalid-noreturn", "", "", "MSC53-CPP"},
    {"clang-diagnostic-varargs", "", "", "EXP58-CPP"},
    {"clang-diagnostic-delete-incomplete", "", "", "EXP57-CPP"},
    {"bugprone-use-after-move", "", "", "EXP63-CPP"},
    {"clang-analyzer-cplusplus.Move", "", "", "EXP63-CPP"},
    {"clang-analyzer-optin.core.EnumCastOutOfRange", "", "", "INT50-CPP"},
    {"clang-analyzer-optin.cplusplus.VirtualCall", "", "", "OOP50-CPP"},
    {"clang-analyzer-cplusplus.PureVirtualCall", "", "", "OOP50-CPP"},
    {"cppcoreguidelines-slicing", "", "", "OOP51-CPP"},
    {"clang-diagnostic-delete-non-abstract-non-virtual-dtor", "", "", "OOP52-CPP"},
    {"clang-diagnostic-delete-abstract-non-virtual-dtor", "", "", "OOP52-CPP"},
    {"clang-diagnostic-reorder-ctor", "", "", "OOP53-CPP"},
    {"bugprone-exception-escape", "'~", "", "DCL57-CPP"},
    {"bugprone-exception-escape", "", "", "ERR55-CPP"},
    {"clang-diagnostic-exceptions", "caught by earlier handler", "", "ERR54-CPP"},
};

// cppcheck's, none of which names a CERT rule.
constexpr CheckOf kCppcheck[] = {
    {"arrayIndexOutOfBounds*", "", "ARR30-C", "CTR50-CPP"},
    {"negativeIndex", "", "ARR30-C", "CTR50-CPP"},
    {"objectIndex", "", "ARR30-C", "CTR50-CPP"},
    {"pointerOutOfBounds*", "", "ARR30-C", "CTR50-CPP"},
    {"ctuArrayIndex", "", "ARR30-C", "CTR50-CPP"},
    {"bufferAccessOutOfBounds", "", "ARR38-C", ""},
    {"ctubufferoverrun", "", "ARR38-C", ""},
    {"containerOutOfBounds*", "", "", "CTR50-CPP"},
    {"negativeContainerIndex", "", "", "CTR50-CPP"},
    {"stlOutOfBounds", "", "", "CTR50-CPP"},
    {"derefInvalidIterator*", "", "", "CTR50-CPP"},
    {"invalidContainer*", "", "", "CTR51-CPP"},
    {"invalidIterator1", "", "", "CTR51-CPP"},
    {"eraseDereference", "", "", "CTR51-CPP"},
    {"iterators*", "", "", "CTR53-CPP"},
    {"mismatchingContainer*", "", "", "CTR53-CPP"},
    {"comparePointers", "", "ARR36-C", "CTR54-CPP"},
    {"subtractPointers", "", "ARR36-C", "CTR54-CPP"},
    {"negativeArraySize", "", "ARR32-C", ""},
    {"deallocuse", "", "MEM30-C", "MEM50-CPP"},
    {"deallocret", "", "MEM30-C", "MEM50-CPP"},
    {"thisUseAfterFree", "", "", "MEM50-CPP"},
    {"doubleFree", "", "MEM30-C", "MEM51-CPP"},
    {"memleak*", "", "MEM31-C", "MEM51-CPP"},
    {"leakReturnValNotUsed", "", "MEM31-C", "MEM51-CPP"},
    {"leakNoVarFunctionCall", "", "MEM31-C", "MEM51-CPP"},
    {"autovarInvalidDeallocation", "", "MEM34-C", "MEM51-CPP"},
    {"invalidFree", "", "MEM34-C", "MEM51-CPP"},
    {"mismatchAllocDealloc", "", "MEM34-C", "MEM51-CPP"},
    {"mallocOnClassError", "", "", "MEM53-CPP"},
    {"mallocOnClassWarning", "", "", "MEM53-CPP"},
    {"nullPointer*", "", "EXP34-C", ""},
    {"ctunullpointer*", "", "EXP34-C", ""},
    {"uninitvar", "", "EXP33-C", "EXP53-CPP"},
    {"legacyUninitvar", "", "EXP33-C", "EXP53-CPP"},
    {"ctuuninitvar", "", "EXP33-C", "EXP53-CPP"},
    {"uninitdata", "", "EXP33-C", "EXP53-CPP"},
    {"uninitstring", "", "EXP33-C", "EXP53-CPP"},
    {"uninitStructMember", "", "EXP33-C", "EXP53-CPP"},
    {"zerodiv*", "", "INT33-C", ""},
    {"shiftTooManyBits*", "", "INT34-C", ""},
    {"shiftNegative*", "", "INT34-C", ""},
    {"integerOverflow*", "", "INT32-C", ""},
    {"invalidTestForOverflow", "", "INT32-C", ""},
    {"AssignmentAddressToInteger", "", "INT36-C", ""},
    {"AssignmentIntegerToAddress", "", "INT36-C", ""},
    {"CastAddressToIntegerAtReturn", "", "INT36-C", ""},
    {"CastIntegerToAddressAtReturn", "", "INT36-C", ""},
    {"floatConversionOverflow", "", "FLP34-C", ""},
    {"autoVariables", "", "DCL30-C", "EXP54-CPP"},
    {"returnDanglingLifetime", "", "DCL30-C", "EXP54-CPP"},
    {"danglingLifetime", "", "DCL30-C", "EXP54-CPP"},
    {"invalidLifetime", "", "DCL30-C", "EXP54-CPP"},
    {"danglingTemp*", "", "DCL30-C", "EXP54-CPP"},
    {"danglingReference", "", "", "EXP54-CPP"},
    {"returnReference", "", "", "EXP54-CPP"},
    {"returnTempReference", "", "", "EXP54-CPP"},
    {"unknownEvaluationOrder", "", "EXP30-C", "EXP50-CPP"},
    {"stringLiteralWrite", "", "STR30-C", ""},
    {"invalidscanf", "", "STR31-C", "STR50-CPP"},
    {"invalidScanfFormatWidth", "", "STR31-C", "STR50-CPP"},
    {"stlcstr", "", "", "STR52-CPP"},
    {"stlcstrthrow", "", "", "STR52-CPP"},
    {"wrongPrintfScanfArgNum", "", "FIO47-C", ""},
    {"invalidPrintfArgType_*", "", "FIO47-C", ""},
    {"invalidScanfArgType_*", "", "FIO47-C", ""},
    {"invalidLengthModifierError", "", "FIO47-C", ""},
    {"overlappingWrite*", "", "EXP43-C", ""},
    {"sprintfOverlappingData", "", "EXP43-C", ""},
    {"invalidPointerCast", "", "EXP39-C", ""},
    {"assignmentInCondition", "", "EXP45-C", ""},
    {"sizeofCalculation", "", "EXP44-C", "EXP52-CPP"},
    {"sizeofFunctionCall", "", "EXP44-C", "EXP52-CPP"},
    {"assertWithSideEffect", "", "PRE31-C", ""},
    {"assignmentInAssert", "", "PRE31-C", ""},
    {"resourceLeak", "", "FIO42-C", "FIO51-CPP"},
    {"useClosedFile", "", "FIO46-C", ""},
    {"IOWithoutPositioning", "", "FIO39-C", "FIO50-CPP"},
    {"va_list_usedBeforeStarted", "", "MSC39-C", ""},
    {"va_start_referencePassed", "", "", "EXP58-CPP"},
    {"missingReturn", "", "MSC37-C", "MSC52-CPP"},
    {"accessMoved", "", "", "EXP63-CPP"},
    {"exceptThrowInDestructor", "", "", "DCL57-CPP"},
    {"throwInNoexceptFunction", "", "", "ERR55-CPP"},
    {"catchExceptionByValue", "", "", "ERR61-CPP"},
    {"virtualCallInConstructor", "", "", "OOP50-CPP"},
    {"pureVirtualCall", "", "", "OOP50-CPP"},
    {"virtualDestructor", "", "", "OOP52-CPP"},
    {"initializerList", "", "", "OOP53-CPP"},
    {"operatorEqToSelf", "", "", "OOP54-CPP"},
    {"memsetClass", "", "", "OOP57-CPP"},
};

struct Checks {
    const CheckOf* first;
    size_t n;
    const CheckOf* begin() const { return first; }
    const CheckOf* end() const { return first + n; }
};
Checks checks_of(const RuleTool& t);

bool is_check(std::string_view pattern, std::string_view check) {
    if (pattern.ends_with('*')) return check.starts_with(pattern.substr(0, pattern.size() - 1));
    return check == pattern;
}

// "cert-err34-c" as "ERR34-C" ("": no such name).
std::string cert_name(std::string_view check) {
    if (!check.starts_with("cert-")) return {};
    std::string id(check.substr(5));
    for (char& c : id)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return id.ends_with("-C") || id.ends_with("-CPP") ? id : std::string();
}

bool of_c(std::string_view rule) { return rule.ends_with("-C"); }

// ------------------------------------------------ clang-tidy

std::string tidy_checks() {
    std::string s = "-*,cert-*";
    std::set<std::string_view> had;
    for (const CheckOf& c : kTidy)
        if (had.insert(c.check).second) s += "," + std::string(c.check);
    return s;
}

// Each file by itself, as many at once as there are processors, each one's
// words in a file of its own; "[3/20]" as a build says it, so that the
// status bar shows how far it is. (Every header's findings: a filter sees a
// header's path as the compiler spells it, so the reader leaves out those
// that aren't the project's.)
std::string tidy_script(const RuleRun& in) {
    const std::string q = sh_word(in.dir);
    std::string s = "echo clang-tidy\n" + sh_word(in.program) + " --list-checks --checks=" + sh_quote(tidy_checks()) + " > " + q + "/tidy.checks 2>/dev/null\n";
    std::string list;
    for (const std::string& f : in.files) list += f + "\n";
    std::string one = "f=$(sed -n \"$1p\" " + q + "/files)\necho \"[$1/" + std::to_string(in.files.size()) + "] ${f##*/}\"\n" + sh_word(in.program) + " --quiet --checks=" + sh_quote(tidy_checks()) +
                      " --header-filter='.*' --extra-arg=-Wunsequenced --extra-arg=-Wreorder-ctor --extra-arg=-Wno-unknown-warning-option";
    if (!in.db_dir.empty()) one += " -p " + sh_word(in.db_dir) + " \"$f\"";
    else one += " \"$f\" -- -I" + sh_word(in.root) + " -I" + sh_word(in.root + "/include") + " -I" + sh_word(in.root + "/src");
    one += " > " + q + "/tidy.$1.out 2> " + q + "/tidy.$1.err\nexit 0\n";
    s += "cat > " + q + "/files <<'BLIT_FILES'\n" + list + "BLIT_FILES\n";
    s += "cat > " + q + "/tidy.sh <<'BLIT_TIDY'\n" + one + "BLIT_TIDY\n";
    return s + "awk '{print NR}' " + q + "/files | xargs -n 1 -P " + std::to_string(std::max(1, in.jobs)) + " sh " + q + "/tidy.sh\n";
}

// "PATH:LINE:COL: KIND: MESSAGE" (false: a line of the source, or of words).
bool said_at(std::string_view line, std::string* path, u32* at, u32* col, std::string* kind, std::string* message) {
    for (const std::string_view k : {"warning", "error", "note", "style", "performance", "portability", "information"}) {
        const std::string mark = ": " + std::string(k) + ": ";
        const size_t m = line.find(mark);
        if (m == std::string_view::npos || m == 0) continue;
        const std::string_view where = line.substr(0, m);
        const size_t c2 = where.rfind(':'), c1 = c2 == std::string_view::npos || c2 == 0 ? std::string_view::npos : where.rfind(':', c2 - 1);
        if (c1 == std::string_view::npos || c1 == 0) continue;
        auto number = [](std::string_view s, u32* n) {
            if (s.empty() || s.size() > 9) return false;
            *n = 0;
            for (const char c : s) {
                if (c < '0' || c > '9') return false;
                *n = *n * 10 + static_cast<u32>(c - '0');
            }
            return true;
        };
        if (!number(where.substr(c1 + 1, c2 - c1 - 1), at) || !number(where.substr(c2 + 1), col)) continue;
        *path = where.substr(0, c1), *kind = k, *message = line.substr(m + mark.size());
        return true;
    }
    return false;
}

// The check named in brackets at a message's end, taken off it.
std::string check_named(std::string* message) {
    const size_t b = message->rfind(" [");
    if (b == std::string::npos || message->back() != ']') return {};
    std::string c = message->substr(b + 2, message->size() - b - 3);
    message->resize(b);
    if (const size_t w = c.find(",-warnings-as-errors"); w != std::string::npos) c.resize(w);
    return c;
}

// A path the tool gave, from the folder it was in.
std::string whole_path(const std::string& from, const std::string& path) {
    return std::filesystem::path(path.starts_with("/") ? path : from + "/" + path).lexically_normal().string();
}

bool left_out(const RuleRun& in, const std::string& path) {
    if (!path.starts_with(in.root + "/")) return true;
    return std::ranges::any_of(in.skip, [&](const std::string& s) { return path.starts_with(in.root + "/" + s + "/"); });
}

void tidy_read(const RuleRun& in, const RuleOutput& out, RuleReport* r) {
    const RuleTool& tool = cert_tools()[0];
    size_t broken = 0;
    std::string first;
    for (size_t i = 0; i < in.files.size(); ++i) {
        const std::string text = out("tidy." + std::to_string(i + 1) + ".out");
        std::string_view rest = text, line;
        const std::string from = i < in.dirs.size() && !in.dirs[i].empty() ? in.dirs[i] : in.root;
        RuleHit hit;  // (the last finding, while its notes come)
        auto add = [&] {
            if (!hit.rule.empty()) rule_hit_add(r, std::move(hit));
            hit = {};
        };
        std::string why;  // the first thing the compiler could not take
        const std::string name = in.files[i].substr(in.files[i].rfind('/') + 1);
        while (take_line(&rest, &line)) {
            std::string path, kind, message;
            u32 at = 0, col = 0;
            if (!said_at(line, &path, &at, &col, &kind, &message)) {
                if (line.starts_with("error: ") && why.empty()) why = line.substr(7), check_named(&why);  // (of the command, with no place)
                continue;
            }
            path = whole_path(from, path);
            if (kind == "note") {
                if (!hit.rule.empty() && message != hit.message && hit.notes.size() < 64) hit.notes.push_back({path, at, col, message});
                continue;
            }
            add();
            const std::string check = check_named(&message);
            const std::string rule = cert_rule_of(tool, check, message, cert_cpp_file(path, in.cpp));
            if (kind == "error" && check.starts_with("clang-diagnostic-") && why.empty()) why = path.substr(path.rfind('/') + 1) + ":" + std::to_string(at) + ": " + message;
            if (rule.empty() || left_out(in, path)) continue;
            hit.rule = rule, hit.path = path, hit.line = at, hit.col = col, hit.message = message;
            hit.severity = kind == "error" ? 1 : 2;
            hit.by.push_back({&tool, check, 0, {}});
        }
        add();
        if (why.empty() && text.empty()) {  // (nothing found, or it never ran)
            const std::string err = out("tidy." + std::to_string(i + 1) + ".err");
            std::string_view e = err;
            while (why.empty() && take_line(&e, &line))
                if (line.starts_with("Error") || line.starts_with("error: ") || line.find("rror while processing") != std::string_view::npos) why = line;
        }
        if (!why.empty() && broken++ == 0) first = (why.starts_with(name + ":") ? "" : name + ": ") + why;
    }
    if (broken)
        r->troubles.push_back("clang could not compile " + std::to_string(broken) + (broken == 1 ? " file" : " files") + ", so clang-tidy checked only part of " + (broken == 1 ? "it" : "them") + ". The first: " + first);
}

std::string tidy_ignore(const std::vector<std::string>& checks) {
    std::string s;
    for (const std::string& c : checks) s += (s.empty() ? "" : ",") + c;
    return "NOLINTNEXTLINE(" + s + ")";
}

// ------------------------------------------------ cppcheck

std::string cppcheck_script(const RuleRun& in) {
    const std::string q = sh_word(in.dir);
    std::string c = sh_word(in.program) + " --enable=warning,style,portability,information --inline-suppr -j " + std::to_string(std::max(1, in.jobs)) +
                    " --template='{file}:{line}:{column}: {severity}: {message} [{id}]' --template-location='{file}:{line}:{column}: note: {info}'"
                    " --suppress=missingInclude --suppress=missingIncludeSystem";
    if (!in.suppressions.empty()) c += " --suppressions-list=" + sh_word(in.suppressions);
    if (in.only.empty()) {
        for (const std::string& s : in.skip) c += " -i " + sh_word(in.root + "/" + s);
        c += in.db_dir.empty() ? " " + sh_word(in.root) : " --project=" + sh_word(in.db_dir + "/compile_commands.json");
    } else {
        c += in.db_dir.empty() ? " " + sh_word(in.only) : " --project=" + sh_word(in.db_dir + "/compile_commands.json") + " --file-filter=" + sh_word(in.only);
    }
    return "echo cppcheck\n" + c + " 2> " + q + "/cppcheck.txt\n";
}

void cppcheck_read(const RuleRun& in, const RuleOutput& out, RuleReport* r) {
    const RuleTool& tool = cert_tools()[1];
    const std::string text = out("cppcheck.txt");
    std::string_view rest = text, line;
    RuleHit hit;
    auto add = [&] {
        if (!hit.rule.empty()) {
            if (hit.notes.size() == 1) hit.notes.clear();  // (one place is the finding's own again)
            rule_hit_add(r, std::move(hit));
        }
        hit = {};
    };
    size_t broken = 0;
    std::string first;
    while (take_line(&rest, &line)) {
        std::string path, kind, message;
        u32 at = 0, col = 0;
        if (!said_at(line, &path, &at, &col, &kind, &message)) {
            if (line.starts_with("cppcheck: error: ")) r->troubles.push_back("cppcheck: " + std::string(line.substr(17)));
            continue;
        }
        path = whole_path(in.root, path);
        if (kind == "note") {
            if (!hit.rule.empty() && hit.notes.size() < 64) hit.notes.push_back({path, at, col, message});
            continue;
        }
        add();
        const std::string check = check_named(&message);
        if (check == "syntaxError" || check == "unknownMacro" || check == "internalAstError" || check == "preprocessorErrorDirective") {
            if (broken++ == 0) first = (path.starts_with(in.root + "/") ? path.substr(in.root.size() + 1) : path) + ":" + std::to_string(at) + ": " + message;
            continue;
        }
        const std::string rule = cert_rule_of(tool, check, message, cert_cpp_file(path, in.cpp));
        if (rule.empty() || left_out(in, path)) continue;
        hit.rule = rule, hit.path = path, hit.line = at, hit.col = col, hit.message = message;
        hit.severity = kind == "error" ? 1 : 2;
        hit.by.push_back({&tool, check, 0, {}});
    }
    add();
    // (Where it gave up, or one file alone was looked at, a suppression of another place matches nothing for no fault of its own.)
    if (!broken && in.only.empty()) r->unused = cppcheck_unused(text);
    if (broken) r->troubles.push_back("cppcheck gave up in " + std::to_string(broken) + (broken == 1 ? " place" : " places") + ". The first: " + first);
}

std::string cppcheck_ignore(const std::vector<std::string>& checks) {
    std::string s;
    for (const std::string& c : checks) s += (s.empty() ? "" : ",") + c;
    return "cppcheck-suppress " + (checks.size() == 1 ? s : "[" + s + "]");
}

Checks checks_of(const RuleTool& t) {
    if (&t == cert_tools().data()) return {std::begin(kTidy), std::size(kTidy)};
    return {std::begin(kCppcheck), std::size(kCppcheck)};
}

}  // namespace

const std::vector<RuleTool>& cert_tools() {
    static const std::vector<RuleTool> t = {
        {"clang-tidy", {"clang-tidy"}, nullptr, tidy_script, tidy_read, tidy_ignore},
        {"cppcheck", {"cppcheck"}, nullptr, cppcheck_script, cppcheck_read, cppcheck_ignore, true},
    };
    return t;
}

std::string cert_rule_of(const RuleTool& tool, std::string_view checks, std::string_view message, bool cpp) {
    std::string best;
    auto better = [&](const std::string& id) {
        if (id.empty() || (!cpp && !of_c(id))) return;
        auto worth = [&](const std::string& r) {  // (a rule of the standard before advice, and C++'s own before C's)
            const CertRule* k = cert_rule(r);
            return (k && !k->advice ? 2 : 0) + (cpp && !of_c(r) ? 1 : 0);
        };
        if (best.empty() || worth(id) > worth(best)) best = id;
    };
    while (!checks.empty()) {
        const size_t c = checks.find(',');
        const std::string_view check = checks.substr(0, c);
        checks = c == std::string_view::npos ? std::string_view() : checks.substr(c + 1);
        better(cert_name(check));
        for (const CheckOf& k : checks_of(tool)) {
            if (!is_check(k.check, check) || (*k.says && message.find(k.says) == std::string_view::npos)) continue;
            better(cpp && *k.cpp ? k.cpp : k.c);
            break;  // (the first row that fits is the one)
        }
    }
    return best;
}

bool cert_cpp_file(std::string_view path, bool header) {
    const size_t dot = path.rfind('.');
    const std::string_view e = dot == std::string_view::npos ? std::string_view() : path.substr(dot + 1);
    return e == "h" ? header : e != "c";
}

std::vector<std::string> cert_looked_for(const RuleTool& tool, std::string_view listed, bool c, bool cpp) {
    std::set<std::string> found;
    std::vector<std::string_view> has;
    std::string_view line;
    while (take_line(&listed, &line)) {
        while (line.starts_with(' ')) line.remove_prefix(1);
        if (line.empty() || line.ends_with(':')) continue;
        has.push_back(line);
        const std::string id = cert_name(line);
        if (!id.empty() && (of_c(id) || cpp)) found.insert(id);
    }
    for (const CheckOf& k : checks_of(tool)) {
        const std::string_view name = k.check;
        // (A compiler's warning is not among a linter's checks.)
        if (!has.empty() && !name.starts_with("clang-diagnostic-") && std::ranges::none_of(has, [&](std::string_view h) { return is_check(name, h); })) continue;
        if (c && *k.c) found.insert(k.c);
        if (cpp) found.insert(*k.cpp ? k.cpp : k.c);
    }
    return {found.begin(), found.end()};
}

std::string cert_coverage(const std::vector<std::string>& looked_for, const std::vector<RuleHit>& hits, bool c, bool cpp) {
    const std::set<std::string> looked(looked_for.begin(), looked_for.end());
    std::set<std::string> found;
    for (const RuleHit& h : hits) found.insert(h.rule);
    std::string kept, none;
    size_t n_kept = 0, n_none = 0;
    for (const CertRule& r : cert_rules()) {
        // (C++'s standard takes over C's rules, so a C++ project has both.)
        if (r.advice || found.contains(r.id) || !(of_c(r.id) ? c || cpp : cpp)) continue;
        const bool l = looked.contains(r.id);
        (l ? kept : none) += "| " + std::string(r.id) + " | " + r.asks + " |\n";
        ++(l ? n_kept : n_none);
    }
    std::string md;
    constexpr const char* kHead = "| Rule | What it asks |\n|---|---|\n";
    if (n_kept) md += "## Looked for, nothing found (" + std::to_string(n_kept) + ")\n\nA tool finds some breaches of a rule, not every one.\n\n" + kHead + kept + "\n";
    if (n_none) md += "## Not looked for by any tool here (" + std::to_string(n_none) + ")\n\nThese are for whoever reviews the code.\n\n" + kHead + none + "\n";
    return md;
}

}  // namespace blit
