# Single check entry point (vault/CONTRACT.md §2). K1 adds the solver build and the C tests.
.PHONY: all check test

all:
	@echo "certero: no sources yet"

test:
	@if ls tests/test_*.py >/dev/null 2>&1; then python3 -m unittest discover -s tests -p 'test_*.py'; fi

check: test
