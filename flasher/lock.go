package main

import (
	"fmt"
	"time"
)

// takeVolume locks and dismounts one volume of the card (disk_windows.go), and fails unless the lock is held: a
// volume that is only dismounted is mounted again by the next program that looks at it, in the middle of the flash.
// Explorer lets go of a fresh card after a moment, so the lock is tried for a while. If a program still has the
// volume open, dismounting it first closes that program's hold on it, and the lock is tried again.
func takeVolume(name string, lock, dismount func() error, wait func(time.Duration)) error {
	try := func(times int) (err error) {
		for i := 0; i < times; i++ {
			if i > 0 {
				wait(250 * time.Millisecond)
			}
			if err = lock(); err == nil {
				return nil
			}
		}
		return err
	}
	lockErr := try(20)
	if lockErr != nil {
		logf("lock %s: %v; dismounting it first", name, describeErr(lockErr))
	}
	if err := dismount(); err != nil {
		return fmt.Errorf("can't dismount %s; close any windows showing the card: %w", name, err)
	}
	if lockErr == nil {
		return nil
	}
	if err := try(8); err != nil {
		logf("lock %s after the dismount: %v", name, describeErr(err))
		return fmt.Errorf("another program is using %s; close any windows or programs showing the card and try again: %w", name, err)
	}
	return nil
}
