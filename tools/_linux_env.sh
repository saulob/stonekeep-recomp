# shellcheck shell=bash
# Sourced by the Linux scripts: the tools packaging/linux/test-deps.sh keeps under /opt/stonekeep-test, for this process
# only. STONEKEEP_TEST_DEPS and STONEKEEP_RESEARCH_PYTHON override them.
sk_deps=${STONEKEEP_TEST_DEPS:-/opt/stonekeep-test}
if [[ -z ${STONEKEEP_RESEARCH_PYTHON:-} && -x $sk_deps/venv/bin/python ]]; then
    export STONEKEEP_RESEARCH_PYTHON=$sk_deps/venv/bin/python
fi
sk_python=${STONEKEEP_RESEARCH_PYTHON:-python3}
if [[ -x $sk_deps/node/bin/node ]]; then export PATH=$sk_deps/node/bin:$PATH; fi
