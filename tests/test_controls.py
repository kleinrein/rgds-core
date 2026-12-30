"""Persisted control profiles, physical shortcuts and save-before-home routing."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'runtime'))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'reference'))
import controls
from game_menu import GameMenu
from library import write_fields


class ControlProfileTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.data = Path(temp.name)
        self.rom = self.data / 'game.nds'

    def test_global_preset_per_game_override_and_inheritance(self):
        controls.save_profile(self.data, {'preset': 'ab-swap', 'shortcut': 'startthenmenu', 'shortcut_action': 'menu'})
        global_profile = controls.load_profile(self.data)
        self.assertEqual(global_profile['bind_a'], 'b')
        controls.set_binding(self.data, 'a', 'r3', self.rom)
        self.assertEqual(controls.load_profile(self.data, self.rom)['bind_a'], 'r3')
        self.assertEqual(controls.load_profile(self.data)['bind_a'], 'b')
        controls.save_profile(self.data, {'inherit': '1'}, self.rom)
        self.assertEqual(controls.load_profile(self.data, self.rom), global_profile)
        self.assertFalse((self.data / 'emulators').exists())

    def test_stick_bindings_default_to_the_dpad_and_survive_other_writes(self):
        profile = controls.load_profile(self.data)
        self.assertEqual(profile['stick_left_up'], 'up')
        self.assertEqual(profile['stick_right_left'], 'none')
        controls.save_profile(self.data, {'stick_left_up': 'a', 'stick_right_right': 'r'})
        controls.set_binding(self.data, 'a', 'b')
        profile = controls.load_profile(self.data)
        self.assertEqual((profile['stick_left_up'], profile['stick_right_right']), ('a', 'r'))
        with self.assertRaises(ValueError):
            controls.save_profile(self.data, {'stick_left_up': 'l2'})

    def test_capture_swaps_duplicate_assignment_and_invalid_write_preserves_file(self):
        controls.set_binding(self.data, 'a', 'b')
        profile = controls.load_profile(self.data)
        self.assertEqual((profile['bind_a'], profile['bind_b']), ('b', 'a'))
        path = self.data / 'controls.ini'
        before = path.read_bytes()
        for fields in ({'bind_a': 'menu'}, {'bind_a': 'a'}, {'shortcut': 'surprise'}, {'preset': 'invalid'}):
            with self.assertRaises(ValueError):
                controls.save_profile(self.data, fields)
            self.assertEqual(path.read_bytes(), before)

    def test_left_handed_and_auxiliary_capture_match_physical_calibration(self):
        profile = controls.preset('left-handed')
        self.assertEqual(
            [profile['bind_' + name] for name in ('a', 'b', 'x', 'y', 'up', 'down', 'left', 'right')],
            ['right', 'down', 'up', 'left', 'x', 'b', 'y', 'a']
        )
        self.assertEqual(
            [controls.captured_source(button=b) for b in (0, 1, 2, 3, 9, 10, 11, 12)],
            ['a', 'b', 'y', 'x', 'l3', 'l2', 'r2', 'r3']
        )
        self.assertIsNone(controls.captured_source(button=8))
        self.assertEqual(controls.evdev_source(1, 311), 'start')
        self.assertEqual(controls.evdev_source(1, 313), 'l3')
        self.assertEqual(controls.captured_source(hat=8), 'left')

    def test_fast_forward_binding_swaps_conflicts_and_inherits_per_game(self):
        controls.set_fast_forward(self.data, 'a')
        profile = controls.load_profile(self.data)
        self.assertEqual(
            (profile['fast_forward_button'], profile['bind_a']), ('a', 'r2')
        )  # A's old slot goes to the default R2 fast-forward key
        controls.set_fast_forward(self.data, 'b')
        profile = controls.load_profile(self.data)
        self.assertEqual((profile['fast_forward_button'], profile['bind_b']), ('b', 'a'))
        controls.set_binding(self.data, 'x', 'b')
        self.assertEqual(controls.load_profile(self.data)['fast_forward_button'], 'x')
        controls.set_fast_forward(self.data, 'l2', self.rom)
        self.assertEqual(controls.load_profile(self.data, self.rom)['fast_forward_button'], 'l2')
        controls.save_profile(self.data, {'inherit': '1'}, self.rom)
        self.assertEqual(controls.load_profile(self.data, self.rom)['fast_forward_button'], 'x')

    def test_hold_release_pause_and_toggle_are_not_sticky_or_repeated(self):
        speed = controls.FastForwardButton()
        speed.configure(dict(fast_forward_button='l2', fast_forward_mode='hold'))
        self.assertEqual(speed.feed('l2', True), 'fast-forward-on')
        self.assertIsNone(speed.feed('l2', True))
        self.assertEqual(speed.pause(), 'fast-forward-off')
        self.assertIsNone(speed.feed('l2', True))
        self.assertIsNone(speed.feed('l2', False))
        self.assertEqual(speed.feed('l2', True), 'fast-forward-on')
        self.assertEqual(speed.feed('l2', False), 'fast-forward-off')
        speed.configure(dict(fast_forward_button='l2', fast_forward_mode='toggle'))
        self.assertEqual(speed.feed('l2', True), 'fast-forward-toggle')
        self.assertIsNone(speed.feed('l2', True))
        self.assertIsNone(speed.feed('l2', False))
        self.assertEqual(speed.feed('l2', True), 'fast-forward-toggle')

    def test_checkpoint_buttons_start_unassigned_and_swap_like_fast_forward(self):
        profile = controls.load_profile(self.data)
        self.assertEqual((profile['save_state_button'], profile['load_state_button']), ('none', 'none'))
        self.assertEqual(profile['fast_forward_button'], 'r2')
        controls.set_action(self.data, 'save_state_button', 'r2')
        controls.set_action(self.data, 'load_state_button', 'l2')
        profile = controls.load_profile(self.data)
        self.assertEqual(
            [profile[key] for key in controls.ACTION_BUTTONS], ['none', 'r2', 'l2']
        )  # R2 moved from fast-forward to saving
        controls.set_binding(self.data, 'a', 'l2')
        profile = controls.load_profile(self.data)
        self.assertEqual((profile['bind_a'], profile['load_state_button']), ('l2', 'a'))
        with self.assertRaises(ValueError):
            controls.save_profile(self.data, {'save_state_button': 'a', 'load_state_button': 'a'})

    def test_save_acts_on_the_press_and_load_only_after_a_hold(self):
        states = controls.StateButtons()
        states.configure(dict(save_state_button='l2', load_state_button='r2'))
        self.assertEqual(states.feed('l2', True, 10), 'save-state')
        self.assertIsNone(states.feed('l2', True, 10.1))
        states.feed('l2', False, 10.2)
        self.assertIsNone(states.feed('r2', True, 20))
        self.assertIsNone(states.poll(20.4))
        states.feed('r2', False, 20.45)  # let go too soon
        self.assertIsNone(states.poll(21))
        states.feed('r2', True, 30)
        self.assertEqual(states.poll(30.5), 'load-state')
        self.assertIsNone(states.poll(31))  # once per hold
        states.feed('r2', False, 31)
        states.feed('r2', True, 40)
        states.cancel()  # a menu came up in between
        self.assertIsNone(states.poll(41))
        self.assertIsNone(states.feed('a', True, 50))

    def test_game_trigger_checkpoint_buttons_need_menu(self):
        from game_menu import MenuInput
        inputs = MenuInput.__new__(MenuInput)
        inputs.profile = dict(save_state_button='l2', load_state_button='a')
        inputs.shortcut, inputs.states, inputs.chorded = controls.Shortcut(), controls.StateButtons(), False
        inputs.states.configure(inputs.profile)
        inputs.system = 'psx'
        self.assertFalse(inputs.state_gate('l2', True))  # the PlayStation's own L2
        self.assertTrue(inputs.state_gate('a', True))
        inputs.shortcut.feed('menu', True, 0)
        self.assertTrue(inputs.state_gate('l2', True))
        self.assertTrue(inputs.chorded)
        inputs.system = 'gba'
        inputs.shortcut.feed('menu', False, .1)
        self.assertTrue(inputs.state_gate('l2', True))

    def test_game_trigger_fast_forward_needs_menu(self):
        from game_menu import MenuInput
        profile = controls.preset()
        self.assertTrue(controls.fast_forward_chorded(profile, 'dc'))
        self.assertTrue(controls.fast_forward_chorded(profile, 'saturn'))
        self.assertFalse(controls.fast_forward_chorded(profile, 'n64'))  # the N64's R2 is no game button
        self.assertFalse(controls.fast_forward_chorded(profile, 'gba'))
        inputs = MenuInput.__new__(MenuInput)
        inputs.shortcut, inputs.speed, inputs.chorded = controls.Shortcut(), controls.FastForwardButton(), False
        inputs.speed.configure(profile)
        inputs.speed_chord = True
        self.assertFalse(inputs.speed_gate('r2', True, 1))  # R2 alone accelerates in Crazy Taxi
        self.assertFalse(inputs.speed_gate('r2', False, 1))
        self.assertTrue(inputs.speed_gate('a', True, 1))
        inputs.shortcut.feed('menu', True, 0)
        self.assertTrue(inputs.speed_gate('r2', True, 1))
        self.assertTrue(inputs.chorded)  # the held Menu opens nothing
        self.assertIsNone(inputs.shortcut.poll(1))
        self.assertEqual(inputs.speed.feed('r2', True, 1), 'fast-forward-on')
        inputs.shortcut.feed('menu', False, .1)
        self.assertTrue(inputs.speed_gate('r2', False, 1))  # Menu let go first still ends it
        self.assertEqual(inputs.speed.feed('r2', False, 1), 'fast-forward-off')
        inputs.speed_chord = False
        self.assertTrue(inputs.speed_gate('r2', True, 1))

    def test_shortcut_chord_works_in_both_orders_and_requires_release(self):
        for first, second in (('start', 'menu'), ('menu', 'start')):
            shortcut = controls.Shortcut()
            self.assertIsNone(shortcut.feed(first, True, 0))
            self.assertEqual(shortcut.feed(second, True, .03), 'home')
            self.assertIsNone(shortcut.poll(.3))
            self.assertIsNone(shortcut.feed(second, True, .4))
            shortcut.feed(first, False, .5)
            shortcut.feed(second, False, .51)
            self.assertIsNone(shortcut.feed(first, True, 1))
            self.assertEqual(shortcut.feed(second, True, 1.01), 'home')

    def test_plain_menu_delay_and_sequence_option(self):
        shortcut = controls.Shortcut()
        shortcut.feed('menu', True, 0)
        shortcut.feed('menu', False, .08)
        self.assertIsNone(shortcut.poll(.149))
        self.assertEqual(shortcut.poll(.151), 'menu')
        self.assertIsNone(shortcut.poll(.3))
        # Held, Menu waits for R (Menu + R is a screenshot), opening at release or after .6 s.
        held = controls.Shortcut()
        held.feed('menu', True, 0)
        self.assertIsNone(held.poll(.4))
        self.assertEqual(held.poll(.6), 'menu')
        sequence = controls.Shortcut('startthenmenu', 'home')
        sequence.feed('start', True, 0)
        sequence.feed('start', False, .05)
        self.assertEqual(sequence.feed('menu', True, .5), 'home')

    def test_home_shortcut_waits_for_checkpoint_and_keeps_failed_game_alive(self):
        class Process:
            result = None

            def poll(self):
                return self.result

            def send_signal(self, _value):
                pass

            def terminate(self):
                self.result = 0

            def kill(self):
                self.result = -9

            def wait(self, timeout=None):
                return self.result

        class Inputs:
            value = 'home'

            def poll(self):
                value, self.value = self.value, False
                return value

            def close(self):
                pass

        child, ui = Process(), Process()
        inputs = Inputs()
        menu = GameMenu(
            child, self.data / 'app', self.data / 'data', 'drastic', self.rom, {'RGDS_MENU_LIVE': '1'}, inputs
        )
        self.addCleanup(menu.close)
        write_fields(self.data / 'data/preferences.ini', dict(auto_save=0))
        with patch('game_menu.subprocess.Popen', return_value=ui):
            menu.poll()
        self.assertEqual(menu.pending['action'], 'save-quit')
        self.assertFalse(menu.restart)
        self.assertIsNone(child.poll())
        token = menu.pending['token']
        write_fields(Path(str(menu.control) + '.result'), dict(token=token, state='save-timeout'))
        menu.poll()
        self.assertIsNone(child.poll())
        self.assertIsNone(menu.pending)
        self.assertIn('state=error', menu.status.read_text())


if __name__ == '__main__': unittest.main()
