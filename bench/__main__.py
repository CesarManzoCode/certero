"""Dispatcher: `python3 -m bench <subcommand> [args]`; one module per topic."""
import importlib
import sys

# subcommand -> (module, function). Each function takes the remaining argv and returns the exit code.
COMMANDS = {
    "license": ("bench.license", "cmd_license"),
    "fetch": ("bench.fetch", "cmd_fetch"),
    "tools": ("bench.build", "cmd_tools"),
    "refs": ("bench.build", "cmd_refs"),
    "format": ("bench.certify", "cmd_format"),
    "modelcheck-selftest": ("bench.certify", "cmd_modelcheck_selftest"),
    "uf20": ("bench.certify", "cmd_uf20"),
    "rnd50": ("bench.certify", "cmd_rnd50"),
    "rnd100": ("bench.certify", "cmd_rnd100"),
    "rnd250": ("bench.certify", "cmd_rnd250"),
    "verified": ("bench.certify", "cmd_verified"),
    "determinism": ("bench.certify", "cmd_determinism"),
    "dimacs": ("bench.criteria", "cmd_dimacs"),
    "reject": ("bench.criteria", "cmd_reject"),
    "diff": ("bench.criteria", "cmd_diff"),
    "instances": ("bench.mainrun", "cmd_instances"),
    "measure": ("bench.mainrun", "cmd_measure"),
    "main-correct": ("bench.mainrun", "cmd_main_correct"),
    "main-cert": ("bench.mainrun", "cmd_main_cert"),
    "crashes": ("bench.mainrun", "cmd_crashes"),
    "vs-minisat": ("bench.mainrun", "cmd_vs_minisat"),
    "proof-columns": ("bench.mainrun", "cmd_proof_columns"),
    "memory": ("bench.mainrun", "cmd_memory"),
    "conditions": ("bench.mainrun", "cmd_conditions"),
    "newbench": ("bench.newbench", "cmd_newbench"),
    "publish": ("bench.report", "cmd_publish"),
    "report": ("bench.report", "cmd_report"),
    "description": ("bench.competition", "cmd_description"),
    "published": ("bench.competition", "cmd_published"),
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
