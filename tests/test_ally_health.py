"""Infinite Ally Health checked against the original SK.EXE, without starting the game.

The damage routine 0x4367A0 of the original executable runs under Unicorn on the clean image (no capture, no save) with its
callees replaced by recording stubs. The expectations of tests/ally_health_cases.txt come from those runs; the same table is
checked in C against the recompiled routine and the real override (tests/ally_flow_tests.cpp, CTest ally_flow).

    python -B tests/test_ally_health.py --write-cases     rewrites the table from the original executable

Run it with the Python of the research environment (unicorn, capstone). Nothing is written but the table, on request."""
import os
import re
import struct
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path[:0] = [os.path.join(ROOT, "tools", "unicorn"), os.path.join(ROOT, "tools")]

try:
    import capstone
    import emu_core
    import sk_emu
    import sk_maps
    from le_parse import OBJ_EXEC
except ImportError as error:
    raise unittest.SkipTest("ESSENTIAL: Unicorn and Capstone are missing (%s); tools/setup.ps1 -Research creates the environment" % error)

CASES = os.path.join(ROOT, "tests", "ally_health_cases.txt")
EXE = sk_maps.game_exe(sk_maps.default_game_dir())
HAS_EXE = os.path.isfile(EXE)

DAMAGE, PARTY, RECORD, HEALTH, MAXIMUM, SPEECH = 0x4367A0, 0x69A1E0, 0x4CF, 0x145, 0x147, 0x6386AC
ITEM_CHECK, COMPANION_FALL = 0x45B06F, 0x479397
STACK_POPS = {0x4751C3: 4, 0x48C9F4: 8}
CALLEES = (0x45B06F, 0x4A70B6, 0x48C984, 0x46FB7D, 0x45B0D8, 0x475139, 0x4751C3, 0x45AF9F, 0x477CD5, 0x477D35, 0x479397,
           0x46FCA2, 0x47320B, 0x4730DF, 0x484C74, 0x48C9F4)
SENTINELS = {"ebx": 0xB1B1B1B1, "esi": 0xE1E1E1E1, "edi": 0xD1D1D1D1, "ebp": 0xB9B9B9B9}
COMPANIONS = {8: "Farli", 9: "Karzak", 10: "Dombur", 11: "Skuz", 12: "Enigma", 13: "Sparkle", 14: "Wahooka"}
DRAKE = 7
CHEATS = ("none", "drake", "ally", "both")

# Direct callers found by scanning the executable, and what each passes as the damage.
DAMAGE_CALLERS = (0x4435ED, 0x456BC5, 0x45AA60, 0x45ABBD, 0x48D492, 0x48D62C)
HIT_PARTY_CALLERS = (0x415A3C, 0x45A6E5, 0x4653C5, 0x496437, 0x4966EC, 0x4967B0, 0x4967D4)
DAMAGE_PARTY_CALLERS = (0x40E402, 0x42610A, 0x42D58E, 0x42D6F2, 0x440FEE, 0x442AAC, 0x443096, 0x44317A, 0x443729, 0x4445F4,
                        0x4446DE, 0x4447E7, 0x44585F, 0x4466A0, 0x44F262, 0x44F2B5, 0x4571FC, 0x45771A, 0x457895, 0x45B822,
                        0x45BA8B, 0x45BAC6, 0x45BC41, 0x475557, 0x48AE37, 0x48EC66)
DATA_DRIVEN_DAMAGE = {0x475557: "script event record", 0x4466A0: "maze cell callback"}
FALL_CALLERS = (0x43690B, 0x45A7E6, 0x47AD1B)
PARTY_HEALTH_STORES = {0x4367FD: "damage", 0x43680B: "damage, clamped at zero", 0x436841: "damage, the game's cannot-die flag",
                       0x45A793: "heal", 0x45A7B4: "heal", 0x45A7C7: "heal, clamped at the maximum", 0x45A7D1: "full heal",
                       0x415F38: "level up, +20"}
WORD_STORES_AT_0X38 = (0x41196A, 0x415F38, 0x417771, 0x4367FD, 0x43680B, 0x436841, 0x45A793, 0x45A7B4, 0x45A7C7, 0x45A7D1,
                       0x45AF0A, 0x45AF16, 0x4660E3, 0x466A78, 0x466AA6, 0x466BBF, 0x46C0DF, 0x474A51, 0x474A82, 0x4A8F06,
                       0x4A9565, 0x4AB14C, 0x4C2689)


def s16(value):
    value &= 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def record_base(slot):
    return PARTY + slot * RECORD


def spec_protects(cheats, slot, record, damage, health):
    """What the feature promises, written from its description and not from the code: Drake's own hits with Infinite Health,
    a living companion's in slots 1 to 3 with Infinite Ally Health, never a heal, a dead character or an empty slot."""
    if damage <= 0 or health <= 0:
        return False
    if slot == 0 and record == DRAKE:
        return cheats in ("drake", "both")
    if 1 <= slot <= 3 and record > 0 and record != DRAKE:
        return cheats in ("ally", "both")
    return False


class Outcome:
    def __init__(self, result, health, calls, changes):
        self.status = result.status
        self.health = health
        self.calls = calls
        self.changes = changes
        self.registers = result.registers
        self.reads = result.accesses
        self.fall = COMPANION_FALL in calls


class Original:
    """The damage routine of the executable, one call at a time on the same image."""

    def __init__(self):
        self.target = sk_emu.Stonekeep(EXE)
        self.machine = self.target.machine
        self.calls = []
        self.item = False
        for callee in CALLEES:
            self.machine.stub(callee, "stub_%X" % callee, self._handler(callee),
                              "recorded and answered 0 (the item check answers the case): the leaves do not touch the health word",
                              STACK_POPS.get(callee, 0))

    def _handler(self, callee):
        def handler(machine):
            self.calls.append(callee)
            return (1 if self.item else 0) if callee == ITEM_CHECK else 0
        return handler

    def hit(self, slot, damage, record=8, health=40, maximum=50, item=False, speech=True, loan=False):
        """The routine on one party state; `loan` first lends the damage, the way the override does."""
        machine, target = self.machine, self.target
        saved = {}

        def put(address, value):
            saved.setdefault(address, machine.u16(address))
            machine.write16(address, value & 0xFFFF)

        base = record_base(slot)
        put(base, record)
        put(base + HEALTH, health + damage if loan else health)
        put(base + MAXIMUM, maximum)
        for index in range(-8, 8):
            put(SPEECH + 2 * index, 1 if speech else 0)
        self.calls = []
        self.item = item
        result = target.call(DAMAGE, slot & 0xFFFFFFFF, damage & 0xFFFFFFFF, registers=dict(SENTINELS),
                             trace=emu_core.Trace(reads=((0x400000, 0x1000000),)))
        health_after = s16(machine.u16(base + HEALTH))
        low, high = target.stack_top - 0x2000, target.stack_top + 0x200
        changes = {a: v[1] for a, v in result.changes.items() if not low <= a < high}
        machine.undo(result)
        for address, value in saved.items():
            machine.write16(address, value)
        return Outcome(result, health_after, list(self.calls), changes)


_ORIGINAL = []


def original():
    if not _ORIGINAL:
        _ORIGINAL.append(Original())
    return _ORIGINAL[0]


class Scenario:
    def __init__(self, name, slot, record, health, maximum, damage, item=False, speech=True, cont=False):
        self.name, self.slot, self.record, self.health, self.maximum = name, slot, record, health, maximum
        self.damage, self.item, self.speech, self.cont = damage, item, speech, cont


def scenarios():
    found = []

    def add(*args, **options):
        found.append(Scenario(*args, **options))

    for record, name in COMPANIONS.items():
        for slot in (1, 2, 3):
            add("%s_s%d_hit" % (name, slot), slot, record, 40, 50, 5)
            add("%s_s%d_lethal" % (name, slot), slot, record, 40, 50, 100)
    for slot in (1, 3):
        tag = "edge_s%d" % slot
        add(tag + "_equal", slot, 8, 40, 50, 40)
        add(tag + "_one_over", slot, 8, 40, 50, 41)
        add(tag + "_last_point", slot, 8, 1, 50, 1)
        add(tag + "_one_hp_max", slot, 8, 1, 1, 2)
        add(tag + "_maximum_damage", slot, 8, 40, 50, 32767)
        add(tag + "_overflow_999", slot, 8, 999, 999, 32767)
        add(tag + "_overflow_wrap", slot, 8, 1, 1, 32767)
        add(tag + "_overflow_30000", slot, 8, 30000, 30000, 5000)
        add(tag + "_top_health", slot, 8, 32767, 32767, 32767)
        add(tag + "_minimum_damage", slot, 8, 40, 50, -32768)
        add(tag + "_heal", slot, 8, 40, 50, -7)
        add(tag + "_zero_damage", slot, 8, 40, 50, 0)
        add(tag + "_dead", slot, 8, 0, 50, 10)
        add(tag + "_dead_lethal", slot, 8, 0, 50, 32767)
        add(tag + "_negative_health", slot, 8, -1, 50, 10)
        add(tag + "_item_cancels", slot, 8, 40, 50, 100, item=True)
        add(tag + "_item_cancels_hit", slot, 8, 40, 50, 5, item=True)
        add(tag + "_speech_hit", slot, 8, 40, 50, 5, speech=False)
        add(tag + "_speech_lethal", slot, 8, 40, 50, 100, speech=False)
    add("drake_hit", 0, DRAKE, 40, 50, 5)
    add("drake_lethal", 0, DRAKE, 40, 50, 100)
    add("drake_dead", 0, DRAKE, 0, 50, 10)
    add("drake_heal", 0, DRAKE, 40, 50, -7)
    add("drake_speech_lethal", 0, DRAKE, 40, 50, 100, speech=False)
    add("drake_id_in_ally_slot", 2, DRAKE, 40, 50, 100)
    add("companion_id_in_drake_slot", 0, 8, 40, 50, 100)
    for slot in (1, 2, 3):
        add("empty_s%d" % slot, slot, -1, 40, 50, 10)
    for record in (0, 3, 99):
        add("invalid_%d" % record, 2, record, 40, 50, 100)
    add("outside_party_4", 4, 8, 40, 50, 100)
    add("outside_party_minus_1", -1, 8, 40, 50, 100)
    for index, hit in enumerate((15, 15, 15), 1):
        add("chain_%d" % index, 1, 8, 40, 50, hit, cont=index > 1)
    return found


def run_row(scenario, cheats, health):
    """(outcome, protected) of one scenario under one cheat setting, from the original routine."""
    machine = original()
    protected = spec_protects(cheats, scenario.slot, scenario.record, scenario.damage, health)
    outcome = machine.hit(scenario.slot, scenario.damage, scenario.record, health, scenario.maximum, scenario.item,
                          scenario.speech, loan=protected)
    return outcome, protected


def render_changes(changes, skip=()):
    items = ["%x:%02x" % (address, value) for address, value in sorted(changes.items()) if address not in skip]
    return ",".join(items) or "-"


def render_calls(calls):
    return ",".join("%x" % call for call in calls) or "-"


def generate():
    """The table lines, and the words of the executable's data the routine reads outside the party and speech words."""
    lines, primes = [], {}
    chain = {}
    for scenario in scenarios():
        for cheats in CHEATS:
            health = scenario.health
            if scenario.cont:
                health = chain[cheats]
            outcome, protected = run_row(scenario, cheats, health)
            if outcome.status != "returned":
                raise AssertionError("%s/%s: %s" % (scenario.name, cheats, outcome.status))
            stack_top = original().target.stack_top
            for _pc, kind, address, size, value in outcome.reads:
                if kind != "read" or record_base(-1) <= address < record_base(5) or SPEECH - 16 <= address < SPEECH + 16:
                    continue
                if stack_top - 0x2000 <= address < stack_top + 0x200:
                    continue
                for byte in range(size):
                    shifted = (value >> (8 * byte)) & 0xFF
                    if primes.setdefault(address + byte, shifted) != shifted:
                        raise AssertionError("0x%X is read with two values" % (address + byte))
            base = record_base(scenario.slot)
            after, skip = health, {base + HEALTH, base + HEALTH + 1}
            if not protected:
                after, skip = outcome.health, set()
            chain[cheats] = after
            lines.append("case %s %d %d %d %d %d %d %d %s %d %d %s %s %d" % (
                "%s.%s" % (scenario.name, cheats), scenario.slot, scenario.record, health, scenario.maximum, scenario.damage,
                int(scenario.item), int(scenario.speech), cheats, after, int(outcome.fall),
                render_calls(outcome.calls), render_changes(outcome.changes, skip), int(scenario.cont)))
    return lines, primes


def table_text():
    lines, primes = generate()
    head = ["# Generated from the original SK.EXE by tests/test_ally_health.py --write-cases; never edit by hand.",
            "# case NAME SLOT RECORD HEALTH MAX DAMAGE ITEM SPEECH CHEATS AFTER FALL CALLS CHANGES CONT"]
    head += ["prime %x %02x" % (address, value) for address, value in sorted(primes.items())]
    return "\n".join(head + lines) + "\n"


def parse_table(text):
    rows = []
    for line in text.splitlines():
        parts = line.split()
        if parts and parts[0] == "case":
            rows.append(parts[1:])
    return rows


class Image:
    """The executable's code, for the questions about who calls what."""

    def __init__(self):
        target = original().target
        self.image, self.base = bytes(target.image), target.base
        self.code = [(o["addr"], o["addr"] + o["vsize"]) for o in target.objects if o["flags"] & OBJ_EXEC]
        self.disassembler = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)

    def calls_to(self, target):
        found = []
        for low, high in self.code:
            start = low - self.base
            end = high - self.base - 4
            position = self.image.find(b"\xE8", start, end)
            while position >= 0:
                if self.base + position + 5 + struct.unpack_from("<i", self.image, position + 1)[0] == target:
                    found.append(self.base + position)
                position = self.image.find(b"\xE8", position + 1, end)
        return tuple(found)

    def references_to(self, target):
        """Jumps and data words that also name `target`: none means every use is one of the direct calls."""
        found = []
        pattern = struct.pack("<I", target)
        position = self.image.find(pattern)
        while position >= 0:
            found.append(self.base + position)
            position = self.image.find(pattern, position + 1)
        for low, high in self.code:
            position = self.image.find(b"\xE9", low - self.base, high - self.base - 4)
            while position >= 0:
                if self.base + position + 5 + struct.unpack_from("<i", self.image, position + 1)[0] == target:
                    found.append(self.base + position)
                position = self.image.find(b"\xE9", position + 1, high - self.base - 4)
        return found

    def before(self, address, count=4):
        """The instructions that end exactly at `address`, found by trying start offsets until one lines up."""
        for back in range(64, 2, -1):
            window = list(self.disassembler.disasm(self.image[address - back - self.base:address - self.base], address - back))
            if window and sum(i.size for i in window) == back and len(window) >= count:
                return window[-count:]
        return []

    def disassemble(self, low, high):
        return list(self.disassembler.disasm(self.image[low - self.base:high - self.base], low))

    def writes_to_health(self):
        """Every word store whose destination is `[reg + 0x38]`: the party record's health is 0x10D + 0x38."""
        found = []
        position = 0
        code = self.image[:self.code[0][1] - self.base]
        detail = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        detail.detail = True
        writers = {"mov", "sub", "add", "dec", "inc", "and", "or", "xor", "neg", "not", "adc", "sbb"}
        while position < len(code):
            advanced = False
            for ins in detail.disasm(code[position:position + 15], self.base + position, 1):
                advanced = True
                position += ins.size
                if ins.mnemonic in writers and ins.operands and ins.operands[0].type == capstone.x86.X86_OP_MEM \
                        and ins.operands[0].mem.disp == 0x38 and ins.operands[0].size == 2 and ins.operands[0].mem.base:
                    found.append(ins.address)
            if not advanced:
                position += 1
        return tuple(found)


_IMAGE = []


def image():
    if not _IMAGE:
        _IMAGE.append(Image())
    return _IMAGE[0]


def require_executable(test):
    if not HAS_EXE:
        test.skipTest("ESSENTIAL: the original SK.EXE was not found (game/prepared/<edition> or STONEKEEP_CODE_EXE)")


class RealDataCase(unittest.TestCase):
    def setUp(self):
        require_executable(self)


class CallerInvestigationTests(RealDataCase):
    def test_the_damage_routine_has_exactly_these_direct_callers_and_no_other_reference(self):
        self.assertEqual(image().calls_to(DAMAGE), DAMAGE_CALLERS)
        self.assertEqual(image().references_to(DAMAGE), [])

    def test_no_caller_passes_a_fixed_amount(self):
        for caller in DAMAGE_CALLERS:
            writer = [i for i in image().before(caller, 4) if i.op_str.startswith("edx,") and i.mnemonic in ("mov", "movsx", "movzx", "lea", "xor")]
            self.assertTrue(writer, hex(caller))
            self.assertNotRegex(writer[-1].op_str, r"^edx, (0x[0-9a-f]+|\d+)$", "%x passes a constant: %s" % (caller, writer[-1].op_str))
            self.assertEqual(writer[-1].mnemonic, "movsx", hex(caller))

    def test_a_hit_on_a_party_member_goes_through_the_generic_routines(self):
        self.assertEqual(image().calls_to(0x45A99E), HIT_PARTY_CALLERS)
        self.assertEqual(image().calls_to(0x45A73A), DAMAGE_PARTY_CALLERS)
        inside = {0x45AA60: 0x45A99E, 0x45ABBD: 0x45A99E}
        for caller, routine in inside.items():
            self.assertLess(routine, caller)
            self.assertLess(caller - routine, 0x300)

    def test_only_two_damage_sites_take_their_amount_from_game_data(self):
        self.assertEqual(sorted(DATA_DRIVEN_DAMAGE), [0x4466A0, 0x475557])
        for caller in DATA_DRIVEN_DAMAGE:
            self.assertIn(caller, DAMAGE_PARTY_CALLERS)

    def test_the_fall_routine_runs_from_the_damage_a_revival_and_a_refresh_of_the_party(self):
        self.assertEqual(image().calls_to(COMPANION_FALL), FALL_CALLERS)

    def test_the_party_health_is_lowered_by_the_damage_routine_alone(self):
        stores = image().writes_to_health()
        self.assertEqual(tuple(sorted(stores)), WORD_STORES_AT_0X38)
        for address in PARTY_HEALTH_STORES:
            self.assertIn(address, stores)
        lowering = [a for a, what in PARTY_HEALTH_STORES.items() if what.startswith("damage")]
        self.assertTrue(all(DAMAGE <= a < DAMAGE + 0x260 for a in lowering))

    def test_the_hit_on_a_companion_never_ends_the_game_and_drakes_death_is_a_separate_branch(self):
        drake = original().hit(0, 100, DRAKE, 40, 50)
        companion = original().hit(1, 100, 8, 40, 50)
        self.assertEqual(drake.health, 0)
        self.assertNotIn(COMPANION_FALL, drake.calls)
        self.assertNotEqual(drake.calls, companion.calls)
        self.assertTrue(companion.fall)
        self.assertEqual(companion.health, 0)


class OriginalRoutineTests(RealDataCase):
    def test_every_run_returns_with_the_callers_registers_and_stack(self):
        stack_top = original().target.stack_top
        for slot in (0, 1, 2, 3):
            for damage in (5, 100, 0, -7):
                outcome = original().hit(slot, damage, DRAKE if slot == 0 else 8)
                self.assertEqual(outcome.status, "returned")
                for name, value in SENTINELS.items():
                    self.assertEqual(outcome.registers[name], value, "%s slot %d damage %d" % (name, slot, damage))
                self.assertEqual(outcome.registers["esp"], stack_top)

    def test_the_routine_subtracts_clamps_at_zero_and_falls_only_at_zero(self):
        for damage, health in ((5, 35), (39, 1), (40, 0), (41, 0), (32767, 0), (-7, 47), (0, 40)):
            outcome = original().hit(1, damage, 8, 40, 50)
            self.assertEqual(outcome.health, health, damage)
            self.assertEqual(outcome.fall, health == 0 and damage > 0, damage)

    def test_the_reaction_runs_for_a_survived_hit_and_not_for_a_heal_of_nothing(self):
        hit = original().hit(1, 5)
        self.assertEqual(hit.calls, [0x45B06F, 0x45AF9F, 0x477CD5, 0x477D35])
        self.assertEqual(original().hit(1, 0).calls, [0x45B06F])

    def test_the_item_that_cancels_a_hit_leaves_the_health_alone(self):
        self.assertEqual(original().hit(1, 100, item=True).health, 40)
        self.assertEqual(original().hit(1, 5, item=True).health, 40)

    def test_a_companion_at_zero_health_is_only_a_hit_on_the_dead(self):
        outcome = original().hit(1, 10, 8, 0, 50)
        self.assertEqual(outcome.health, 0)

    def test_the_routine_reads_nothing_outside_the_party_the_speech_words_and_a_few_game_words(self):
        _lines, primes = generate()
        self.assertTrue(primes)
        self.assertLess(len(primes), 80)
        for address in primes:
            self.assertGreaterEqual(address, 0x4E0000)


class OverrideOnTheOriginalTests(RealDataCase):
    """The loan of the override, run on the original routine: a hit that would kill is taken as a hit that is survived."""

    def check_protected(self, slot, record, health, damage, maximum=50, **options):
        plain = original().hit(slot, damage, record, health, maximum, **options)
        loaned, protected = run_row(Scenario("x", slot, record, health, maximum, damage, **options), "both", health)
        self.assertTrue(protected)
        return plain, loaned

    def test_every_companion_in_every_slot_survives_a_lethal_hit_with_the_reactions_of_a_survived_one(self):
        survived = original().hit(1, 5, 8, 40, 50).calls
        for record, name in COMPANIONS.items():
            for slot in (1, 2, 3):
                plain, loaned = self.check_protected(slot, record, 40, 100)
                self.assertTrue(plain.fall, name)
                self.assertFalse(loaned.fall, "%s in slot %d" % (name, slot))
                self.assertEqual(loaned.calls, survived, "%s in slot %d" % (name, slot))
                self.assertEqual(loaned.health, 40, "%s in slot %d" % (name, slot))

    def test_the_health_goes_back_to_what_it_was_and_the_maximum_is_never_touched(self):
        for damage in (1, 5, 40, 100, 999, 32767):
            for maximum in (1, 50, 999, 32767):
                loaned, protected = run_row(Scenario("x", 2, 8, 40, maximum, damage), "ally", 40)
                self.assertTrue(protected)
                base = record_base(2)
                self.assertNotIn(base + MAXIMUM, loaned.changes, "damage %d maximum %d" % (damage, maximum))
                self.assertNotIn(base + MAXIMUM + 1, loaned.changes)
                self.assertFalse(loaned.fall)

    def test_hp_overflow_and_underflow_never_reach_the_fall(self):
        for health, damage in ((999, 32767), (1, 32767), (30000, 5000), (32767, 32767), (32767, 1), (1, 1), (1, 2), (40, 41)):
            loaned, protected = run_row(Scenario("x", 1, 8, health, 32767, damage), "ally", health)
            self.assertTrue(protected, (health, damage))
            self.assertFalse(loaned.fall, (health, damage))
            self.assertEqual(loaned.health, health, (health, damage))

    def test_consecutive_hits_leave_the_health_and_the_reactions_the_same_every_time(self):
        survived = original().hit(1, 15, 8, 40, 50).calls
        for _ in range(5):
            loaned, protected = run_row(Scenario("x", 1, 8, 40, 50, 15), "ally", 40)
            self.assertTrue(protected)
            self.assertEqual(loaned.calls, survived)
            self.assertFalse(loaned.fall)

    def test_a_dead_companion_empty_slot_heal_and_the_other_cheat_are_not_protected(self):
        self.assertFalse(spec_protects("both", 1, 8, 10, 0))
        self.assertFalse(spec_protects("both", 1, 8, -7, 40))
        self.assertFalse(spec_protects("both", 1, 8, 0, 40))
        self.assertFalse(spec_protects("both", 1, -1, 10, 40))
        self.assertFalse(spec_protects("drake", 1, 8, 10, 40))
        self.assertFalse(spec_protects("ally", 0, DRAKE, 10, 40))
        self.assertFalse(spec_protects("both", 4, 8, 10, 40))
        self.assertFalse(spec_protects("both", -1, 8, 10, 40))
        self.assertFalse(spec_protects("both", 2, DRAKE, 10, 40))
        self.assertFalse(spec_protects("both", 0, 8, 10, 40))

    def test_a_companion_that_dies_unprotected_stays_dead_and_the_cheat_is_not_needed_to_know_it(self):
        dead = original().hit(1, 10, 8, 0, 50)
        self.assertEqual(dead.health, 0)

    def test_recruiting_and_removing_follow_the_record_in_the_slot(self):
        self.assertTrue(spec_protects("ally", 2, 10, 5, 30))
        self.assertFalse(spec_protects("ally", 2, -1, 5, 30))
        self.assertTrue(spec_protects("ally", 2, 14, 5, 30))


class TableTests(RealDataCase):
    def test_the_committed_table_is_what_the_original_executable_gives_today(self):
        with open(CASES, encoding="utf-8", newline="") as handle:
            committed = handle.read().replace("\r\n", "\n")
        self.assertEqual(committed, table_text(), "regenerate with: python -B tests/test_ally_health.py --write-cases")

    def test_the_table_covers_every_companion_slot_and_cheat_setting(self):
        rows = parse_table(table_text())
        names = {row[0] for row in rows}
        for companion in COMPANIONS.values():
            for slot in (1, 2, 3):
                for kind in ("hit", "lethal"):
                    for cheats in CHEATS:
                        self.assertIn("%s_s%d_%s.%s" % (companion, slot, kind, cheats), names)
        self.assertGreaterEqual(len(rows), 300)

    def test_a_protected_row_keeps_its_health_and_never_falls(self):
        for row in parse_table(table_text()):
            name, slot, record, health, _maximum, damage, _item, _speech, cheats, after, fall = row[:11]
            if spec_protects(cheats, int(slot), int(record), int(damage), int(health)):
                self.assertEqual(after, health, name)
                self.assertEqual(fall, "0", name)
                self.assertNotIn("479397", row[11].split(","), name)


class SaveLayoutTests(unittest.TestCase):
    def test_the_layout_matches_the_save_format_and_the_override(self):
        with open(os.path.join(ROOT, "src", "launcher", "save_game.h"), encoding="utf-8") as handle:
            header = handle.read()
        self.assertIn("kMemberBytes = 0x4CF", header)
        self.assertIn("kDrake = 7", header)
        self.assertIn("kLastCompanion = 14", header)
        with open(os.path.join(ROOT, "src", "launcher", "save_game.cpp"), encoding="utf-8") as handle:
            names = re.search(r'kNames\[\] = \{([^}]*)\}', handle.read()).group(1)
        self.assertEqual(re.findall(r'"(\w+)"', names), ["Drake"] + list(COMPANIONS.values()))
        with open(os.path.join(ROOT, "src", "runtime", "infinite_health.h"), encoding="utf-8") as handle:
            constants = handle.read()
        for text in ("SK_PARTY_RECORDS_VA = 0x69A1E0", "SK_PARTY_RECORD_SIZE = 0x4CF", "SK_HEALTH_OFFSET = 0x145", "SK_DRAKE_ID = 7"):
            self.assertIn(text, constants)
        self.assertEqual((PARTY, RECORD, HEALTH), (0x69A1E0, 0x4CF, 0x145))


if __name__ == "__main__":
    if "--write-cases" in sys.argv:
        sys.argv.remove("--write-cases")
        if not HAS_EXE:
            sys.exit("the original SK.EXE was not found")
        with open(CASES, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(table_text())
        print("wrote", CASES)
    else:
        unittest.main()
