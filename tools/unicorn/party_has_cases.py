"""SK.EXE's party_has (0x45B0D8) run under Unicorn on inventories of our own, its answer recorded for every item type, so
stonekeep_objective_tests can check the runtime's port (objectives.c) against the original. The key masks are the
executable's own. Development only: needs build/research-venv; writes one file outside the repository.
    python -B tools/unicorn/party_has_cases.py <out.bin> [cases]
    STONEKEEP_PARTY_CASES=<out.bin> stonekeep_objective_tests"""
import os
import random
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sk_emu  # noqa: E402

PARTY_HAS = 0x45B0D8
ITEMS, ITEM_BYTES, ITEM_COUNT, NEXT = 0x67E2E0, 0x2F, 2000, 0x18
HAND, BACKPACK = 0x69C6A8, 0x69C69C
PARTY, MEMBER_BYTES = 0x69A1E0, 0x4CF
SLOTS = (0x63, 0x65, 0x33, 0x35, 0x37, 0x39)
LOW, LOW_SIZE = 0x4EC000, 0x1000      # the key masks
HIGH, HIGH_SIZE = 0x67E000, 0x1F000   # the item table up to the hand and the backpack
KEYRING, KEYS = 175, range(153, 175)
INTERESTING = (41, 105, 127, 133, 169, 178, 179, 180, 181, 182, 183, 184, 185, 186, 233, 234, 235, 236, KEYRING) + tuple(KEYS)


def word(machine, address, value):
    machine.write(address, struct.pack("<h", value))


def inventory(machine, rng):
    machine.write(HIGH, bytes(HIGH_SIZE))
    free = rng.sample(range(ITEM_COUNT), 120)

    def item():
        index = free.pop()
        kind = rng.choice(INTERESTING) if rng.random() < 0.7 else rng.randrange(1, 256)
        word(machine, ITEMS + index * ITEM_BYTES, kind)
        if kind == KEYRING:
            word(machine, ITEMS + index * ITEM_BYTES + 0x2B, rng.randrange(-0x8000, 0x8000))
            word(machine, ITEMS + index * ITEM_BYTES + 0x2D, rng.randrange(-0x8000, 0x8000))
        return index

    word(machine, HAND, item() if rng.random() < 0.5 else -5)
    chain = [item() for _ in range(rng.randrange(0, 30))]
    word(machine, BACKPACK, chain[0] if chain else -4)
    for here, after in zip(chain, chain[1:] + [-4]):
        word(machine, ITEMS + here * ITEM_BYTES + NEXT, after)
    for member in range(4):
        base = PARTY + member * MEMBER_BYTES
        word(machine, base, rng.randrange(0, 40) if rng.random() < 0.7 else -1)
        for slot in SLOTS:
            word(machine, base + slot, item() if rng.random() < 0.5 else rng.choice((-1, 0)))


def refuse_inside_repository(path):
    real, repo = os.path.realpath(path), os.path.realpath(os.path.join(HERE, os.pardir, os.pardir))
    try:
        inside = os.path.commonpath([real, repo]) == repo
    except ValueError:  # another drive
        inside = False
    if inside or os.path.isdir(real):
        raise SystemExit("refusing %s: write the cases outside the repository, to a new file" % real)
    return real


def main():
    if len(sys.argv) not in (2, 3):
        print(__doc__)
        return 2
    out = refuse_inside_repository(sys.argv[1])
    count = int(sys.argv[2]) if len(sys.argv) == 3 else 24
    target = sk_emu.Stonekeep()
    machine, rng = target.machine, random.Random(0x45B0D8)
    held = 0
    with open(out, "wb") as f:
        f.write(b"SKPH0001" + struct.pack("<I", count))
        for case in range(count):
            inventory(machine, rng)
            answers = bytearray()
            for kind in range(256):
                result = target.call(PARTY_HAS, kind)
                if not result.complete:
                    raise SystemExit("case %d type %d: %s %s" % (case, kind, result.status, result.detail))
                answers.append(1 if result.registers["eax"] & 0xFFFF else 0)
            held += sum(answers)
            f.write(machine.read(LOW, LOW_SIZE) + machine.read(HIGH, HIGH_SIZE) + bytes(answers))
    print("party_has: %d inventories, %d answers, %d held" % (count, count * 256, held))
    return 0


if __name__ == "__main__":
    sys.exit(main())
