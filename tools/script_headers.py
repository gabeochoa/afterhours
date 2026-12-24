"""Script headers, Python side.

A mirror of src/plugins/e2e_testing/script_headers.h, because the runner
that decides what to launch is Python and the game that reads the script
is C++, and two parsers that nearly agree are how a test runs with different
flags on the web than it does natively. tests/script_headers_parity_test.cpp
and tools/test_script_headers.py run the same fixture strings; change one
and change the other.

`# spawn:` carries two meanings games already use, told apart by shape:
one word is where the player starts (`# spawn: valley`), more than one is
a process to spawn beside the suite (`# spawn: server ./server --port 1`).
Main used to call the first an error.
"""

from __future__ import annotations

import json
import urllib.parse
from dataclasses import dataclass, field
from pathlib import Path


@dataclass
class ScriptHeaders:
    timeout_seconds: float | None = None
    flags: list[str] = field(default_factory=list)
    requirements: list[str] = field(default_factory=list)
    batch: str = ""
    spawn_location: str = ""
    spawns: list[dict] = field(default_factory=list)
    wait_for_logs: list[dict] = field(default_factory=list)
    errors: list[str] = field(default_factory=list)


def split_shell_words(text: str) -> tuple[list[str], str]:
    words, current = [], ""
    in_single = in_double = escaped = has = False
    for ch in text:
        if escaped:
            current += ch
            escaped, has = False, True
        elif ch == "\\" and not in_single:
            escaped = True
        elif ch == "'" and not in_double:
            in_single, has = not in_single, True
        elif ch == '"' and not in_single:
            in_double, has = not in_double, True
        elif ch.isspace() and not in_single and not in_double:
            if has:
                words.append(current)
                current, has = "", False
        else:
            current += ch
            has = True
    if has:
        words.append(current)
    return words, "unterminated quote" if (in_single or in_double) else ""


def parse_script_headers_text(text: str) -> ScriptHeaders:
    headers = ScriptHeaders()
    for line_number, line in enumerate(text.splitlines(), 1):
        trimmed = line.strip(" \t\r\n")
        if not trimmed:
            continue
        if trimmed[0] != "#":
            break
        body = trimmed[1:].strip(" \t\r\n")
        if ":" not in body:
            continue
        key, _, value = body.partition(":")
        key, value = key.strip(), value.strip(" \t\r\n")
        where = f"line {line_number}: # {key}:"
        if key == "timeout":
            raw = value[:-1] if value[-1:] in ("s", "S") else value
            try:
                seconds = float(raw)
                if seconds <= 0 or raw.strip() != raw:
                    raise ValueError
                headers.timeout_seconds = seconds
            except ValueError:
                headers.errors.append(
                    f"{where} expected seconds > 0, got '{value}'")
        elif key == "flags":
            words, error = split_shell_words(value)
            if error:
                headers.errors.append(f"{where} {error}")
            else:
                headers.flags += words
        elif key == "requires":
            headers.requirements += [
                w for w in value.replace(",", " ").split() if w]
        elif key == "batch":
            headers.batch = value
        elif key == "spawn":
            words, error = split_shell_words(value)
            if error:
                headers.errors.append(f"{where} {error}")
            elif not words:
                headers.errors.append(f"{where} expected a place or a command")
            elif len(words) == 1:
                headers.spawn_location = words[0]
            else:
                headers.spawns.append({"label": words[0], "argv": words[1:]})
        elif key == "wait_for_log":
            left, sep, rest = value.partition(":")
            if sep and left and not any(c in left for c in " \t"):
                spec = {"label": left, "needle": rest.strip(" \t\r\n")}
            else:
                spec = {"label": "", "needle": value}
            if not spec["needle"]:
                headers.errors.append(f"{where} expected a log needle")
            else:
                headers.wait_for_logs.append(spec)
    return headers


def parse_script_headers(path: str | Path) -> ScriptHeaders:
    try:
        return parse_script_headers_text(Path(path).read_text())
    except OSError:
        headers = ScriptHeaders()
        headers.errors.append(f"cannot read script: {path}")
        return headers


def script_argv(script: str, headers: ScriptHeaders, *,
                default_spawn: str = "", spawn_flag: str = "--spawn",
                script_flag: str = "--test-script",
                extra: list[str] | None = None) -> list[str]:
    """The argv a native runner would use, so the web one can use it too.

    The game's own default place is the caller's to name; a library that
    hardcoded one game's gym would be a surprise in every other game.
    A spawn the flags already carry wins over both.
    """
    argv = list(headers.flags)
    spawn = headers.spawn_location or default_spawn
    already = any(a == spawn_flag or a.startswith(spawn_flag + "=")
                  for a in argv)
    if spawn and not already:
        argv.append(f"{spawn_flag}={spawn}")
    if headers.timeout_seconds:
        argv.append(f"--timeout={headers.timeout_seconds:g}")
    argv += extra or []
    argv.append(f"{script_flag}={script}")
    return argv


def args_query(argv: list[str]) -> str:
    """?args= for tools/web/shell.html.

    A JSON array, not a comma join: an argument may contain a comma, a
    space, or an equals sign, and the game should get back the argv the
    runner built rather than a re-split of it.
    """
    return "args=" + urllib.parse.quote(
        json.dumps(argv, separators=(",", ":")), safe="")
