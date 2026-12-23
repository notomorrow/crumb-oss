#!/usr/bin/env python3

import argparse
from pathlib import Path

HEADER_LINES = [
	"// ----------------------------------------",
	"// Copyright (c) 2026 No Tomorrow Games.",
	"// SPDX-License-Identifier: BSD-3-Clause",
	"// ----------------------------------------",
]

EXTENSIONS = {".hpp", ".cpp", ".h", ".c", ".inl"}
SKIP_DIRS = {".git", "build", "out", "vcpkg_installed"}

def has_header(text: str) -> bool:
	head = "\n".join(text.splitlines()[:5])
	return "SPDX-License-Identifier:" in head or "Copyright (c)" in head


def process_file(path: Path, dry_run: bool) -> bool:
	raw = path.read_bytes()
	newline = "\r\n" if b"\r\n" in raw else "\n"
	text = raw.decode("utf-8")

	if has_header(text):
		return False

	header = newline.join(HEADER_LINES) + newline + newline
	updated = header + text.lstrip("\r\n")

	if not dry_run:
		path.write_bytes(updated.encode("utf-8"))

	return True


def main() -> None:
	parser = argparse.ArgumentParser()
	parser.add_argument("roots", nargs="*", default=["Source", "Tests"])
	parser.add_argument("--dry-run", action="store_true")
	args = parser.parse_args()

	updated = 0
	for root_str in args.roots:
		root = Path(root_str)
		if not root.exists():
			continue
		for path in sorted(root.rglob("*")):
			if not path.is_file() or path.suffix not in EXTENSIONS:
				continue
			if any(part in SKIP_DIRS for part in path.parts):
				continue
			if process_file(path, args.dry_run):
				updated += 1
				if args.dry_run:
					print(f"would update {path}")

	print(f"Modified {updated} files.")
	
	if args.dry_run:
		print("This is a dry run, no files have been modified.")


if __name__ == "__main__":
	main()