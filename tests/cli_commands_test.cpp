#include "check.h"
#include "cli/commands.h"

int main()
{
    const auto level = [](const char* line) { return cli::parseCommand(line).brightness; };
    const auto fails = [](const char* line) {
        const auto command = cli::parseCommand(line);
        return command.brightness == 0 && !command.error.isEmpty();
    };
    CHECK(level("brightness 1") == 1);
    CHECK(level("  brightness   5\r") == 5);
    CHECK(fails("brightness"));
    CHECK(fails("brightness 0"));
    CHECK(fails("brightness 6"));
    CHECK(fails("brightness 3 4"));
    CHECK(fails("brightness high"));
    CHECK(fails("volume 3"));
    CHECK(level("") == 0 && cli::parseCommand("").error.isEmpty());
    if (test::failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", test::failures);
        return 1;
    }
    std::puts("all command tests passed");
    return 0;
}
