#pragma once
// The C++ test frameworks (GoogleTest, Catch2, doctest), a row each: what
// says that a program or a file uses one, how its program is asked for its
// tests and told to run some of them, what its report calls them, and how a
// new project gets it. A new one is a row here, and its list's reading in
// parse_framework_list (tests.cpp).
#include <array>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct CppTests {
    // How its program lists its tests: "Suite." with names under it; JSON, or
    // a name a line; the names between two rules.
    enum Listing : u8 { kSuites, kJsonOrNames, kBetweenRules };
    struct Ask {
        std::string_view arguments;  // that list them ("": no other way)
        std::string_view has;        // an answer without this is none: the next way is tried
    };

    std::string_view name;                     // TestCase::framework, the New project form's choice
    std::array<std::string_view, 6> includes;  // a file that includes one of these uses it (a part of the #include's line)
    std::array<std::string_view, 2> words;     // its programs have these in them: known without running one
    Listing listing;
    std::array<Ask, 2> ask;

    // Some tests alone: their names after `filter`, `between` each two, with
    // a \ before each of `escaped` (a comma would split a name, a bracket
    // make a Catch2 tag). `short_filter`: the same argument's other name.
    std::string_view filter, short_filter;
    char between;
    std::string_view escaped;
    std::array<std::string_view, 4> report;  // the arguments that write a JUnit report, its path after the last
    std::string_view seed;                   // the argument for the seed of what it draws at random
    bool suites;                             // a report's class is the test's suite ("Suite.Name"); else its name may have a section's after a "/"

    // A new project's: CMake's package, the target to link, and what is
    // fetched where there is no vcpkg.
    std::string_view find, link, vcpkg, repository, tag, fetched, fetched_first;
    std::string_view cmake;  // CMake's words that find the tests of the program @T@
    std::string_view test;   // its first test's file, after the project's include: @ID@ the project, @CALL@ what is 5
    std::string_view header;  // what that file starts with
};

inline constexpr CppTests kCppTests[] = {
    {.name = "GoogleTest",
     .includes = {"gtest/", "gmock/"},
     .words = {"gtest_list_tests"},
     .listing = CppTests::kSuites,
     .ask = {{{"--gtest_list_tests", ""}}},
     .filter = "--gtest_filter=",
     .short_filter = "",
     .between = ':',
     .escaped = "",
     .report = {"--gtest_output=xml:"},
     .seed = "--gtest_random_seed=",
     .suites = true,
     .find = "GTest CONFIG REQUIRED",
     .link = "GTest::gtest_main",
     .vcpkg = "gtest",
     .repository = "https://github.com/google/googletest.git",
     .tag = "v1.17.0",
     .fetched = "googletest",
     .fetched_first = "set(INSTALL_GTEST OFF CACHE BOOL \"\" FORCE)\n",
     .cmake = "include(GoogleTest)\ngtest_discover_tests(@T@)\n",
     .test = "TEST(@ID@, Adds) { EXPECT_EQ(@CALL@, 5); }\n",
     .header = "#include <gtest/gtest.h>\n"},
    {.name = "doctest",
     .includes = {"doctest"},
     .words = {"list-test-cases"},
     .listing = CppTests::kBetweenRules,
     .ask = {{{"--list-test-cases --no-colors", ""}}},
     .filter = "--test-case=",
     .short_filter = "-tc=",
     .between = ',',
     .escaped = ",\\",
     .report = {"--reporters=junit", "--out="},
     .seed = "--rand-seed=",
     .suites = false,
     .find = "doctest CONFIG REQUIRED",
     .link = "doctest::doctest",
     .vcpkg = "doctest",
     .repository = "https://github.com/doctest/doctest.git",
     .tag = "v2.4.12",
     .fetched = "doctest",
     .fetched_first = "",
     .cmake = "add_test(NAME @T@ COMMAND @T@)\n",
     .test = "TEST_CASE(\"adds\") { CHECK(@CALL@ == 5); }\n",
     .header = "#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN\n#include <doctest/doctest.h>\n"},
    {.name = "Catch2",
     .includes = {"catch2/", "catch.hpp", "catch_"},
     .words = {"--list-tests", "--reporter"},
     .listing = CppTests::kJsonOrNames,
     .ask = {{{"--list-tests --reporter json", "{"}, {"--list-tests --verbosity quiet", ""}}},
     .filter = "",
     .short_filter = "",
     .between = ',',
     .escaped = ",\\[]",
     .report = {"--reporter", "console", "--reporter", "JUnit::out="},
     .seed = "--rng-seed=",
     .suites = false,
     .find = "Catch2 3 CONFIG REQUIRED",
     .link = "Catch2::Catch2WithMain",
     .vcpkg = "catch2",
     .repository = "https://github.com/catchorg/Catch2.git",
     .tag = "v3.8.1",
     .fetched = "Catch2",
     .fetched_first = "",
     .cmake = "add_test(NAME @T@ COMMAND @T@)\n",
     .test = "TEST_CASE(\"adds\") { REQUIRE(@CALL@ == 5); }\n",
     .header = "#include <catch2/catch_test_macros.hpp>\n"},
};

// The row called that; null: no framework of these.
constexpr const CppTests* cpp_tests(std::string_view name) {
    for (const CppTests& f : kCppTests)
        if (f.name == name) return &f;
    return nullptr;
}

// Lines of sh that say which one the program "$p" uses, by the words in it
// (it is not run): "GoogleTest PROGRAM", or nothing.
inline std::string cpp_tests_which() {
    std::string sh;
    for (const CppTests& f : kCppTests) {
        sh += sh.empty() ? "if " : "elif ";
        for (size_t i = 0; i < f.words.size() && !f.words[i].empty(); ++i) sh += std::string(i ? " && " : "") + "grep -a -q -e " + std::string(f.words[i]) + " \"$p\"";
        sh += "; then echo \"" + std::string(f.name) + " $p\"; ";
    }
    return sh + "fi";
}

}  // namespace blit
