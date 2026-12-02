#!/usr/bin/env python3
"""bin/check refuses what it is there to refuse, on made-up trees."""

import importlib.machinery
import importlib.util
import tempfile
import unittest
from pathlib import Path

_path = Path(__file__).resolve().parent.parent / "bin" / "check"
_loader = importlib.machinery.SourceFileLoader("shelfkit_check", str(_path))
_spec = importlib.util.spec_from_loader("shelfkit_check", _loader)
check = importlib.util.module_from_spec(_spec)
_loader.exec_module(check)


class CheckSources(unittest.TestCase):
    def setUp(self):
        self._folder = tempfile.TemporaryDirectory()
        self.addCleanup(self._folder.cleanup)
        self.root = Path(self._folder.name) / "kit"
        self.qt = Path(self._folder.name) / "qt6"
        for header in ("QtCore/QString", "QtCore/qglobal.h", "QtNetwork/QNetworkReply", "QtTest/QTest",
                       "QtQuick/QQuickItem"):
            self.write(self.qt / header, "")
        self.write(self.root / "src/shelfkit/core/kit.h", "")
        self.write(self.root / "src/shelfkit/quick/kititem.h", "")

    def write(self, path: Path, text: str):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def modules(self) -> list[Path]:
        return [self.qt / module for module in ("QtCore", "QtNetwork", "QtTest")]

    def problems(self, relative: str, text: str) -> list[str]:
        self.write(self.root / relative, text)
        return check.check_sources(self.root, [self.qt, *self.modules()])

    def test_the_kit_s_own_qt_s_and_the_standard_library_s_headers_pass(self):
        self.assertEqual([], self.problems("src/shelfkit/core/a.cpp", (
            '#include "shelfkit/core/kit.h"\n#include "kit.h"\n#include <shelfkit/core/kit.h>\n'
            '#include <QString>\n#include <QtCore/qglobal.h>\n#include <QNetworkReply>\n'
            '#include <vector>\n#include "a.moc"\n')))
        self.assertEqual([], self.problems("src/shelfkit/quick/b.cpp", (
            '#include "shelfkit/quick/kititem.h"\n#include "shelfkit/core/kit.h"\n#include <QQuickItem>\n')))

    def test_a_header_of_an_app_is_refused_with_its_place(self):
        problems = self.problems("src/shelfkit/quick/b.cpp", '#include <QString>\n  #  include "library.h"\n')
        self.assertEqual(1, len(problems))
        self.assertIn("src/shelfkit/quick/b.cpp:2:", problems[0])
        self.assertIn('"library.h" is not a file of the kit', problems[0])

    def test_an_angled_header_that_is_no_one_s_is_refused(self):
        for name in ("app/library.h", "library.h", "shelfkit/core/missing.h"):
            self.assertEqual(1, len(self.problems("tests/quick/t.cpp", f"#include <{name}>\n")), name)

    def test_the_core_may_not_include_qt_quick(self):
        for include in ("<QQuickItem>", "<QtQuick/QQuickItem>", '"shelfkit/quick/kititem.h"',
                        "<shelfkit/quick/kititem.h>"):
            for folder in ("src/shelfkit/core", "tests/core"):
                problems = self.problems(f"{folder}/c.cpp", f"#include {include}\n")
                self.assertEqual(1, len(problems), f"{include} in {folder}")
                (self.root / folder / "c.cpp").unlink()

    def test_only_the_core_s_tests_may_use_qt_test(self):
        self.assertEqual([], self.problems("tests/core/t.cpp", "#include <QTest>\n"))
        self.assertEqual(1, len(self.problems("src/shelfkit/core/c.cpp", "#include <QTest>\n")))

    def test_no_sources_or_no_qt_headers_is_a_failure_not_a_pass(self):
        empty = Path(self._folder.name) / "empty"
        empty.mkdir()
        self.assertEqual(1, len(check.check_sources(empty, self.modules())))
        self.assertEqual(1, len(check.check_sources(self.root, [self.qt])))


if __name__ == "__main__":
    unittest.main()
