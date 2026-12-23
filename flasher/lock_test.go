package main

import (
	"errors"
	"testing"
	"time"
)

func TestTakeVolume(t *testing.T) {
	busy := errors.New("access denied")
	for _, c := range []struct {
		name        string
		lockAfter   int // the lock works from this try on; -1: only once dismounted; -2: never
		dismountBad bool
		ok          bool
	}{
		{"free", 1, false, true},
		{"busy for a moment", 5, false, true},
		{"held until dismounted", -1, false, true},
		{"always held", -2, false, false},
		{"dismount fails", 1, true, false},
	} {
		tries, dismounted, locked := 0, false, false
		err := takeVolume("E:", func() error {
			tries++
			if c.lockAfter > 0 && tries >= c.lockAfter || c.lockAfter == -1 && dismounted {
				locked = true
				return nil
			}
			return busy
		}, func() error {
			if c.dismountBad {
				return busy
			}
			dismounted = true
			return nil
		}, func(time.Duration) {})
		if (err == nil) != c.ok {
			t.Errorf("%s: %v", c.name, err)
		}
		if err == nil && !(locked && dismounted) {
			t.Errorf("%s: went on with locked=%v dismounted=%v", c.name, locked, dismounted)
		}
		if err != nil && !errors.Is(err, busy) {
			t.Errorf("%s: lost the cause: %v", c.name, err)
		}
	}
}
