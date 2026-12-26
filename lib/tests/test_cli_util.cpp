// The command line's shared helpers (app/cli_util.hpp): the argument walk, both exit codes, and that a failure is a value or a throw, never the end of the process.
#include "sub0platform/testing/check.hpp"

#include "cli_util.hpp"

#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace sub0canvas::app;

int main()
{
    {
        const char* argv[] = {"sub0canvas", "history", "--repo", "r", "a.cpp", "", "--max", "--", "--", "--not-an-option"};
        Args args(10, argv, 2);
        std::vector<std::string> seen;
        while (const auto a = args.next()) {
            if (!a->operand) {
                const auto value = args.value(a->text);
                CHECK(value.has_value());
                seen.push_back(a->text + "=" + *value);
            } else seen.push_back("operand " + a->text);
        }
        // An option's value is taken as it is, even "--"; the next "--" ends the options.
        const std::vector<std::string> expected{"--repo=r", "operand a.cpp", "operand ", "--max=--", "operand --not-an-option"};
        CHECK(seen == expected);
    }
    {
        const char* argv[] = {"sub0canvas", "snapshot", "--repo"};
        Args args(3, argv, 2);
        const auto a = args.next();
        CHECK(a.has_value() && !a->operand);
        const auto value = args.value("--repo");
        CHECK(!value.has_value());
        CHECK_EQ(value.error().code, kUsageError);
        CHECK_EQ(value.error().message, std::string{"--repo needs a value"});
        CHECK(!args.next().has_value());
    }
    {
        CHECK(requireRevision("--rev", "HEAD~2").has_value());
        CHECK(requireRevision("--rev", "feature/$name;v2").has_value());   // no shell reads it
        for (const char* bad : {"", "-n1", "--output=x", "a\nb"}) {
            const auto refused = requireRevision("--rev", bad);
            CHECK(!refused.has_value());
            CHECK_EQ(refused.error_or(CliError{}).code, 2);
        }
        CHECK(requireValue("a path", "routes/$id.tsx").has_value());
        CHECK(requireValue("a path", "-dashed").has_value());
        CHECK_EQ(requireValue("a path", "").error_or(CliError{}).message, std::string{"a path needs a value on one line"});
        CHECK(!requireValue("a path", "a\nb").has_value());
    }
    {
        CHECK_EQ(parseCount("--max-files", "0").value_or(1), std::size_t{0});
        CHECK_EQ(parseCount("--max-files", "150").value_or(0), std::size_t{150});
        CHECK_EQ(parseCount("--max-file-bytes", "200000").value_or(0), std::size_t{200000});
        // Read whole or refused: no partial read, no sign wrapping to a huge count, no overflow.
        for (const char* bad : {"", "abc", "8abc", "8 ", " 8", "-1", "+8", "0x10", "99999999999999999999999999"}) {
            const auto refused = parseCount("--max-files", bad);
            CHECK(!refused.has_value());
            CHECK_EQ(refused.error_or(CliError{}).code, 2);
            CHECK_EQ(refused.error_or(CliError{}).message, std::string{"invalid value for --max-files"});
        }
    }
    {
        int code = 0;
        std::string message;
        try {
            fail("could not do it", kOperationalError);
        } catch (const CliError& e) {
            code = e.code;
            message = e.message;
        }
        CHECK_EQ(code, 1);
        CHECK_EQ(message, std::string{"could not do it"});
        code = 0;
        try {
            orFail(requireValue("--repo", ""));
        } catch (const CliError& e) {
            code = e.code;
        }
        CHECK_EQ(code, 2);
    }
    {
        const std::string id40 = "0123456789abcdef0123456789abcdef01234567";
        const std::string id64 = id40 + "0123456789abcdef01234567";
        CHECK(isContentId(id40));
        CHECK(!isContentId(id64));
        CHECK(!isContentId("0123456789ABCDEF0123456789abcdef01234567"));
        CHECK(!isContentId("short"));
        CHECK(isGitOid(id40));
        CHECK(isGitOid(id64));
        CHECK(!isGitOid(id40 + "0"));
        CHECK(validActorName("person/a"));
        CHECK(validActorName("agent/b"));
        CHECK(!validActorName("person/"));
        CHECK(!validActorName("agent/"));
        CHECK(!validActorName("bot/x"));
        const std::string hex = randomHex(8);
        CHECK_EQ(hex.size(), std::size_t{16});
        CHECK(hex.find_first_not_of("0123456789abcdef") == std::string::npos);
        CHECK(hex != randomHex(8));
        CHECK(nowEpochSeconds() > 0);
    }
    {   // a request on the standard input: whole up to the bound, refused past it
        const auto given = [](const std::string& text) {
            std::istringstream input(text);
            auto* const before = std::cin.rdbuf(input.rdbuf());
            std::cin.clear();
            const auto got = readBoundedStdin(4);
            std::cin.rdbuf(before);
            std::cin.clear();
            return got;
        };
        CHECK(given("") == std::string{});
        CHECK(given("abcd") == std::string("abcd"));
        CHECK(!given("abcde").has_value());
    }
    return finish();
}
