#!/bin/sh
# Pocket Native's Power setting on RG DS OS: the handheld's power mode decides the clocks (runtime/game_clocks.py,
# power modes), so the engine's own saver/balanced/performance change nothing here. It only says so in the game's log.
echo "power $1: left to RG DS Core's power mode"
