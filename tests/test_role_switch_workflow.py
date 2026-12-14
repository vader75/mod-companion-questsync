from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / 'src/mod_companion_questsync.cpp').read_text(encoding='utf-8')
WORKFLOW = (ROOT / 'src/RoleSwitch.inc').read_text(encoding='utf-8')


def balanced_block(text, start_marker):
    """The *definition* at start_marker, up to the brace that closes it.

    Slicing to a comment marker means the fixture silently swallows whatever follows the function,
    which is how it picked up declarations it has no types for. Two more traps are handled here:
    braces inside the parameter list ("= {}") do not count, and a forward declaration of the same
    name (ending in ';') is skipped in favour of the definition."""
    pos = 0
    while True:
        start = text.find(start_marker, pos)
        if start < 0:
            raise AssertionError(f'{start_marker!r} not found')
        i = start + len(start_marker)
        parens = 1 if start_marker.endswith('(') else 0
        while i < len(text):
            ch = text[i]
            if ch == '(':
                parens += 1
            elif ch == ')':
                parens -= 1
            elif parens == 0 and ch == ';':
                break                      # a declaration, not the definition
            elif parens == 0 and ch == '{':
                return _close_block(text, start, i)
            i += 1
        pos = start + len(start_marker)


def _close_block(text, start, body):
    depth = 0
    for i in range(body, len(text)):
        if text[i] == '{':
            depth += 1
        elif text[i] == '}':
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    raise AssertionError(f'unbalanced block at {start!r}')


class RoleSwitchWorkflow(unittest.TestCase):
    def test_druid_role_is_reachable_and_has_a_wire_tree_name(self):
        self.assertIn('kSpecTreeNames[CLASS_DRUID + 1][3]', SOURCE)
        mapping = SOURCE.split('    int RoleSpecTab(', 1)[1].split('    uint32 SpecPoints', 1)[0]
        self.assertNotIn('cls > 10', mapping)
        self.assertIn('case CLASS_DRUID:        return heal ? 2 : 1;', mapping)

    def test_command_and_watcher_share_pending_processor(self):
        command = SOURCE.split('static bool HandleRoleCommand', 1)[1].split('static bool HandleQuietCommand', 1)[0]
        watcher = SOURCE.split('void ReconcileRoles(Player* owner)', 1)[1].split('void ReconcileEngagement', 1)[0]
        self.assertIn('ProcessPendingRoleSwitch(', command)
        self.assertIn('ProcessPendingRoleSwitch(', watcher)
        self.assertNotIn('SetCompanionRole(', command)

    def test_a_strategy_miss_is_retried_before_it_is_refused(self):
        # a companion summoned a moment ago may have no combat engine to write into, and playerbots
        # drops strategy edits that land in a half-built one - so a miss is a wait, not a refusal
        self.assertIn('kRoleStrategyAttempts = 3', SOURCE)
        self.assertIn('kRoleStrategySettleSeconds = 15', SOURCE)
        self.assertIn('ai->SelectiveResetStrategies(BOT_STATE_COMBAT);', WORKFLOW)
        self.assertIn('if (state.nextTryAt && now < state.nextTryAt)', WORKFLOW)
        # the wait must put the loadout back exactly as it was before the attempt
        self.assertIn('RestoreRoleStrategies(ai, strategies, BOT_STATE_COMBAT)', WORKFLOW)
        # and it must stay bounded: a strategy that can never stick still ends in a refusal
        self.assertIn('timeLeft && triesLeft', WORKFLOW)
        self.assertIn('refuse(failure + (restored', WORKFLOW)

    def test_saved_item_guids_are_excluded_from_inventory_release(self):
        release = (ROOT / 'src/CuratedDelivery.inc').read_text(encoding='utf-8')
        self.assertIn('!IsSavedRoleItem(bot->GetGUID().GetCounter(), item->GetGUID())', release)
        self.assertIn('state.saved[previous] = { hands, talents };', WORKFLOW)

    def test_defer_restore_round_trip_and_publish_once(self):
        compiler = os.environ.get('CXX') or shutil.which('cl') or shutil.which('c++')
        if not compiler:
            if os.environ.get('CQ_REQUIRE_CXX'):
                self.fail('C++20 compiler required')
            self.skipTest('C++20 compiler not available')
        fixture = Path(__file__).with_name('role_switch.cpp.in').read_text(encoding='utf-8')
        processor = balanced_block(WORKFLOW, '    bool ProcessPendingRoleSwitch(')
        reconcile = balanced_block(WORKFLOW, '    bool ReconcileCompanionSpec(')[len('    bool ReconcileCompanionSpec('):]
        # the replacement below supplies the "struct RoleStrategyEdit" prefix itself
        # the edits function reads the per-class rule table, so that travels with it
        edits = (balanced_block(SOURCE, '    struct ClassRule') + ';\n' +
                 balanced_block(SOURCE, '    ClassRule constexpr kClassRules[]') + ';\n' +
                 balanced_block(SOURCE, '    struct RoleStrategyEdit') + ';\n' +
                 balanced_block(SOURCE, '    std::vector<RoleStrategyEdit> RoleStrategyEdits(') + '\n' +
                 # the "strategies" scenario drives the real applier, not the fixture's stand-in,
                 # and the applier leans on the disarm guard and the revert path
                 balanced_block(SOURCE, '    constexpr char const* kSpecStrategies[]') + ';\n' +
                 balanced_block(SOURCE, '    bool WouldDisarm(') + '\n' +
                 balanced_block(SOURCE, '    std::string RevertRoleStrategies(') + '\n' +
                 balanced_block(SOURCE, '    std::string ApplyRoleStrategies('))
        with tempfile.TemporaryDirectory(dir=ROOT) as folder:
            source, exe = Path(folder) / 'test.cpp', Path(folder) / 'test.exe'
            source.write_text(fixture.replace('// PRODUCTION_PROCESS', processor)
                              .replace('// PRODUCTION_SPEC', 'bool ReconcileCompanionSpec(' + reconcile)
                              .replace('// PRODUCTION_EDITS', edits), encoding='utf-8')
            flags = (['/nologo', '/std:c++20', '/EHsc', f'/Fe{exe}']
                     if Path(compiler).stem.lower() in {'cl', 'clang-cl'} else ['-std=c++20', '-o', str(exe)])
            built = subprocess.run([compiler, *flags, str(source)], cwd=folder, capture_output=True, text=True,
                                   timeout=60)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            for scenario in ('round-trip', 'strategies', 'gear-only', 'wrong-tree', 'controlled',
                             'strategies-retry', 'strategies-refused', 'priest-healer', 'warrior-tank'):
                with self.subTest(scenario=scenario):
                    run = subprocess.run([str(exe), scenario], cwd=folder, capture_output=True, text=True, timeout=15)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == '__main__':
    unittest.main()
