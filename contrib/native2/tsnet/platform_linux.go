package main

import (
	"fmt"
	"os"
	"path/filepath"
	"syscall"
)

func secureDirectory(path string) error {
	if err := os.MkdirAll(path, 0700); err != nil {
		return err
	}
	return os.Chmod(path, 0700)
}

func lockDirectory(path string) (func(), error) {
	f, err := os.OpenFile(filepath.Join(path, "network.lock"), os.O_CREATE|os.O_RDWR, 0600)
	if err != nil {
		return nil, err
	}
	if err = syscall.Flock(int(f.Fd()), syscall.LOCK_EX|syscall.LOCK_NB); err != nil {
		f.Close()
		return nil, fmt.Errorf("another BTCN2 network instance owns this data directory: %w", err)
	}
	return func() { f.Close() }, nil
}
