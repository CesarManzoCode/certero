"""Dispatcher: `python3 -m bench <subcommand> [args]`; one module per topic."""
import importlib
import sys

# subcommand -> (module, function). Each function takes the remaining argv and returns the exit code.
COMMANDS = {
    "license": ("bench.license", "cmd_license"),
    "fetch": ("bench.fetch", "cmd_fetch"),
    "tools": ("bench.build", "cmd_tools"),
    "refs": ("bench.build", "cmd_refs"),
}


def main(argv):
    if len(argv) < 2 or argv[1] not in COMMANDS:
        print("usage: python3 -m bench <subcommand>", file=sys.stderr)
        print("subcommands: " + " ".join(sorted(COMMANDS)), file=sys.stderr)
        return 2
    module, func = COMMANDS[argv[1]]
    return getattr(importlib.import_module(module), func)(argv[2:])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
