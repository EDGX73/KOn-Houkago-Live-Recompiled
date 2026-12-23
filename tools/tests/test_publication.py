"""Publication controls: the audit blocks game material, personal data and
secrets, and the public-to-private path mapping is exact. Synthetic data only;
runs on any machine (also a public clone or a CI runner)."""
import importlib.util
import hashlib
import os
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch
from types import SimpleNamespace

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))


def load(name):
    spec = importlib.util.spec_from_file_location(name, TOOLS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


audit_public = load("audit_public")
import_public = load("import_public")
export_public = load("export_public")
# Built at run time so that this file does not contain what the audit blocks.
PROFILE = b"C:" + b"\\" + b"Users" + b"\\"
UNIT = b"recomp_" + b"unit_0012"
LABEL = b"L_" + b"088EAC44"


def findings(data, path="src/sample.cpp", mode="source"):
    audit = audit_public.Audit(mode)
    audit.allowlist = []
    audit.check(path, data)
    return {rule for _, rule, _ in audit.findings}


class AuditTests(unittest.TestCase):
    def test_only_public_overlay_supplies_assistant_instructions(self):
        def excluded(name):
            return any(export_public.fnmatch.fnmatch(name, pattern) for pattern in export_public.EXCLUDE)

        for name in ("AGENTS.md", ".claude/CLAUDE.md", "CLAUDE.md", "Jugar.cmd"):
            self.assertTrue(excluded(name), name)
        self.assertFalse(excluded("public_overlay/AGENTS.md"))
        root = Path(__file__).resolve().parents[2]
        if (root / "public_overlay").is_dir():
            self.assertTrue((root / "public_overlay" / "AGENTS.md").is_file())
            self.assertFalse((root / "public_overlay" / "CLAUDE.md").exists())

    def test_private_assistant_configuration_is_ignored(self):
        root = Path(__file__).resolve().parents[2]
        rules = (root / ".gitignore").read_text(encoding="utf-8").splitlines()
        self.assertIn("/.claude/", rules)

    def test_untracked_source_stops_export_before_fetch(self):
        status = SimpleNamespace(stdout=b"?? src/new_header.hpp\0")
        with patch.object(export_public, "git", return_value=status) as git:
            with self.assertRaisesRegex(SystemExit, "untracked"):
                export_public.preflight(SimpleNamespace(allow_dirty=False))
            git.assert_called_once_with(export_public.ROOT, "status", "--porcelain", "-z", "--untracked-files=all")

    def test_name_exception_uses_current_payload_and_one_digest(self):
        audit = audit_public.Audit("source")
        payload = b"synthetic"
        audit.allowlist = [{"path": "test.iso", "rule": "game-extension",
                            "reason": "synthetic input", "sha256": hashlib.sha256(payload).hexdigest()}]
        with patch.object(audit_public.hashlib, "sha256", wraps=hashlib.sha256) as digest:
            audit.check("test.iso", payload)
            digest.assert_called_once_with(payload)
        self.assertEqual(len(audit.allowed), 1)
        audit.check("test.iso", payload + b"changed")
        self.assertIn("game-extension", {rule for _, rule, _ in audit.findings})

    def test_content_pinned_exception_rejects_changed_payload(self):
        payload = (LABEL + b':\n') * 10
        audit = audit_public.Audit('source')
        audit.allowlist = [{'path': 'tools/patch.cpp', 'rule': 'game-code',
                            'reason': 'synthetic reviewed fixture',
                            'sha256': hashlib.sha256(payload).hexdigest()}]
        audit.check('tools/patch.cpp', payload)
        self.assertEqual(len(audit.allowed), 1)
        self.assertEqual(audit.findings, [])
        audit.check('tools/patch.cpp', payload + b'changed')
        self.assertIn('game-code', {rule for _, rule, _ in audit.findings})

    def test_plain_source_passes(self):
        self.assertEqual(findings(b"int main() { return 0; }\n"), set())

    def test_release_notes_are_allowed_in_release_package(self):
        notes = b"## English\n\n### Changes\n\n- **Bold** and [link](https://example.com)\n"
        self.assertEqual(findings(notes, "K-On Houkago Live Recompiled/novedades.md", "release"), set())
        self.assertEqual(findings(notes, "K-On.Houkago.Live.Recompiled-v0.8.0-actualizacion.zip!/port/novedades.md", "release"), set())

    def test_game_formats_by_magic(self):
        iso = bytearray(0x8010)
        iso[0x8001:0x8006] = b"CD001"
        mips_elf = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack("<HH", 2, 8) + bytes(64)
        for data in (bytes(iso), b"CPK " + bytes(64), b"~PSP" + bytes(64), b"\0PBP" + bytes(64),
                     b"\0PSF" + bytes(64), mips_elf):
            self.assertIn("game-magic", findings(data, "docs/notes.txt"))

    def test_game_names_and_folders(self):
        self.assertIn("game-name", findings(b"x", "PSP_GAME/USRDIR/std.cpk"))
        self.assertIn("game-extension", findings(b"x", "a/b.iso"))
        self.assertIn("game-name", findings(b"x", "work/recompiled_corrected/x.cpp"))
        self.assertIn("game-name", findings(b"x", "userdata/ms0/PSP/SAVEDATA/A/B.konpc"))

    def test_translated_game_code(self):
        unit = b"void " + UNIT + b"(Runtime &rt) {}\n" + (LABEL + b":\n") * 10
        self.assertIn("game-code", findings(unit))
        self.assertEqual(findings(b'out << "recomp_unit_" << id;'), set())  # the generator itself

    def test_personal_paths_and_words(self):
        self.assertIn("personal-path", findings(PROFILE + b"somebody\\Documents\\x"))
        self.assertIn("personal-path", findings(b"/c/" + b"Users/somebody/x"))
        self.assertEqual(findings(PROFILE + b"<usuario>\\x and " + PROFILE + b"Public"), set())
        os.environ["KON_AUDIT_EXTRA_WORDS"] = "Zyxwvut"
        try:
            self.assertIn("personal-data", findings(b"made by zyxwvut."))
            self.assertEqual(findings(b"made by zyxwvutsr."), set())  # whole words only
        finally:
            del os.environ["KON_AUDIT_EXTRA_WORDS"]

    def test_secrets_but_not_pem_constants(self):
        self.assertIn("secret", findings(b"token=ghp_" + b"a1" * 20))
        key = b"-----BEGIN RSA PRIVATE KEY-----\nMIIEowIBAAKCAQEAq7BFUpkGp3+XQ3ZYgXRkpxwzVnI2Ff5ZkF\n"
        self.assertIn("secret", findings(key, "notes.txt"))
        constant = b'MZ"-----BEGIN RSA PRIVATE KEY-----"\0'
        self.assertEqual(findings(constant, "pkg/third_party/ffmpeg/bin/avformat-62.dll", "release"), set())

    def test_binaries_in_source_and_release_layout(self):
        self.assertIn("binary-in-source", findings(b"MZ\0\0" + bytes(100), "tools/x.bin"))
        self.assertEqual(findings(b"\x89PNG\r\n\x1a\n\0\0", "assets/branding/icon.png"), set())
        self.assertIn("unexpected-binary", findings(b"MZ" + bytes(10), "pkg/bin/game.exe", "release"))
        game = b"MZ" + bytes(40 << 20)
        self.assertIn("large-binary", findings(game, "pkg/K-On Houkago Live Recompiled.exe", "release"))
        self.assertEqual(findings(b"MZ" + bytes(1000), "pkg/K-On Houkago Live Recompiled.exe", "release"), set())

    def test_allowlist_needs_matching_rule(self):
        audit = audit_public.Audit("source")
        audit.allowlist = [{"path": "tools/patch.py", "rule": "game-code", "reason": "test"}]
        audit.check("tools/patch.py", (LABEL + b":\n") * 10)
        audit.check("tools/patch.py", PROFILE + b"somebody\\x")
        self.assertEqual({r for _, r, _ in audit.findings}, {"personal-path"})
        self.assertEqual(len(audit.allowed), 1)

    def test_commit_metadata_allows_external_email_but_blocks_owner_real_email(self):
        def check_commit(an, ae, cn=None, ce=None, body="Update docs", *, owner_ids=None, extra_word=None):
            cn = an if cn is None else cn
            ce = ae if ce is None else ce
            raw = f"{'a' * 40}\x00{an}\x00{ae}\x00{cn}\x00{ce}\x00{body}\x01".encode("utf-8")
            prev = os.environ.get("KON_AUDIT_EXTRA_WORDS")
            if extra_word is not None:
                os.environ["KON_AUDIT_EXTRA_WORDS"] = extra_word
            try:
                audit = audit_public.Audit("source")
                if owner_ids is not None:
                    audit.owner_identities |= set(owner_ids)
                with patch.object(audit_public, "_git", return_value=raw):
                    audit.check_commit_metadata(".", "base..head")
                return {rule for _, rule, _ in audit.findings}
            finally:
                if extra_word is not None:
                    if prev is None:
                        del os.environ["KON_AUDIT_EXTRA_WORDS"]
                    else:
                        os.environ["KON_AUDIT_EXTRA_WORDS"] = prev

        # External contributors may use their own public e-mail or a no-reply address.
        self.assertEqual(check_commit("Contributor", "contrib@example.com"), set())
        self.assertEqual(check_commit("Contributor", "12345+Contributor@users.noreply.github.com"), set())
        # Owner handle with GitHub no-reply passes; with a real e-mail is blocked (author or committer).
        self.assertEqual(check_commit("EDGX73", "92487113+EDGX73@users.noreply.github.com"), set())
        self.assertEqual(check_commit("EDGX73", "owner@example.com"), {"git-identity"})
        self.assertEqual(check_commit("Contributor", "contrib@example.com", "edgx73", "owner@example.com"), {"git-identity"})
        self.assertEqual(check_commit("OtherName", "edgx73@example.com"), {"git-identity"})
        # Owner's private identity or extra personal words remain blocked even under another handle.
        self.assertIn("git-identity", check_commit("OtherName", "secretowner@example.com", owner_ids={"secretowner@example.com"}))
        self.assertIn("personal-data", check_commit("OtherName", "zyxwvut@example.com", extra_word="Zyxwvut"))
        # External commits are still scanned for Windows profile paths and secrets.
        self.assertIn("personal-path", check_commit("Contributor", "contrib@example.com", body="Path " + PROFILE.decode() + "alice\\x"))
        self.assertIn("secret", check_commit("Contributor", "contrib@example.com", body="token=ghp_" + "a1" * 20))


class ImportMappingTests(unittest.TestCase):
    def test_overlay_files_go_back_to_public_overlay(self):
        patch = ("diff --git a/AGENTS.md b/AGENTS.md\n--- a/AGENTS.md\n+++ b/AGENTS.md\n@@ -1 +1 @@\n-a\n+b\n"
                 "diff --git a/src/x.cpp b/src/x.cpp\n--- a/src/x.cpp\n+++ b/src/x.cpp\n@@ -1 +1 @@\n-a\n+b\n"
                 "diff --git a/.github/new.yml b/.github/new.yml\nnew file mode 100644\n--- /dev/null\n+++ b/.github/new.yml\n")
        mapped = import_public.map_overlay(patch, {"AGENTS.md", ".github/new.yml"})
        self.assertIn("diff --git a/public_overlay/AGENTS.md b/public_overlay/AGENTS.md\n", mapped)
        self.assertIn("+++ b/public_overlay/AGENTS.md\n", mapped)
        self.assertIn("diff --git a/src/x.cpp b/src/x.cpp\n", mapped)
        self.assertIn("+++ b/public_overlay/.github/new.yml\n", mapped)
        self.assertIn("--- /dev/null\n", mapped)
        self.assertIn("+b\n", mapped)


if __name__ == "__main__":
    unittest.main()
