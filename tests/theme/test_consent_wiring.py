"""The consent for the device location is wired in the device code.

ThemeWeb.cpp does not build on the host (it needs the web server and LittleFS), so this reads the
source of the routes, the same way tests/rain/check_theme_wiring.py reads the upload. The logic
the routes call (LocationConsent, the index line, the hosts) is tested in test_consent.cpp, and
the fetch itself in test_mode_flow_location.h. What this file holds is what only the routes do:

  - POST /api/themes/location exists, with the login and the Host/Origin check of the other routes;
  - a revoke does not need the package (and so no memory), a grant reads it;
  - an install and a delete of an ID drop the switch of that ID (the index line, and the set);
  - the set is filled from the index at boot, and GET /api/themes tells its answer;
  - the fetch asks the consent before it reads the location;
  - a factory reset (handleFactory in WebPortal.cpp) switches every consent off.

What the routes answer (409, 500, the factory reset) is also driven on the host in test_location_route.cpp.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WEB = (ROOT / "src/features/theme/ThemeWeb.cpp").read_text()
CATALOG = (ROOT / "src/features/theme/ThemeCatalog.h").read_text()
MODE = (ROOT / "src/features/theme/ThemeMode.cpp").read_text()
STATUS = (ROOT / "src/StatusJson.h").read_text()
PORTAL = (ROOT / "src/WebPortal.cpp").read_text()


def body(source, signature, closing="\n}\n"):
    """The text of the function whose first line starts with `signature`, up to its closing brace
    (at column 0, or the one that `closing` says for a member function defined in a class)."""
    start = source.find(signature)
    assert start >= 0, f"no function {signature!r}"
    end = source.find(closing, start)
    assert end >= 0, f"no end of {signature!r}"
    return source[start:end]


class RouteTests(unittest.TestCase):
    def test_the_route_is_registered_as_a_post_next_to_the_others(self):
        self.assertRegex(WEB, r'web\.on\("/api/themes/location", HTTP_POST, setLocationConsent\);')
        # after select and delete are registered, in the same block
        self.assertLess(WEB.index('web.on("/api/themes/select"'), WEB.index('web.on("/api/themes/location"'))
        self.assertLess(WEB.index('web.on("/api/themes/location"'), WEB.index("removeSidecars();"))

    def test_the_handler_checks_the_login_and_the_guard_first(self):
        handler = body(WEB, "void setLocationConsent()")
        # auth() is requireAuth of WebPortal.cpp: guardRequest() (Host/Origin), then the login
        self.assertTrue(re.match(r"void setLocationConsent\(\) \{\n  if \(!auth\(\)\) return;\n", handler), handler[:120])

    def test_the_handler_reads_the_id_like_select_and_delete_and_a_boolean(self):
        # The one reader of the body (requestId) also reads `allow` when the route asks for it, after the
        # ID has passed the same checks as for select and delete.
        handler = body(WEB, "void setLocationConsent()")
        self.assertIn("requestId(id, &allow, &shown)", handler)
        reader = body(WEB, "bool requestId(")
        self.assertIn("is<bool>()", reader)
        self.assertIn("Expected JSON with id and allow", reader)
        # a grant also reads the hosts the page showed, a string; the body is read up to 512 bytes for this route, 128 for the others
        self.assertIn("(allow ? 512u : 128u)", reader)
        self.assertIn("if (*allow && hosts) {", reader)
        self.assertIn('!doc["hosts"].is<const char*>()', reader)
        self.assertIn("Expected JSON with id, allow and hosts", reader)
        self.assertLess(reader.index('*allow = doc["allow"].as<bool>();'), reader.index('doc["hosts"]'))
        self.assertLess(reader.index("Invalid theme ID"), reader.index("Expected JSON with id and allow"))
        self.assertLess(reader.index("if (allow)"), reader.index("is<bool>()"))
        self.assertIn('*allow = doc["allow"].as<bool>();', reader)
        # a false `allow` is the revoke, which comes before anything that reads the package
        self.assertLess(handler.index("if (!allow) {"), handler.index("locationConsent().set(id.c_str(), false)"))
        self.assertEqual(WEB.count("requestId(id)"), 2)   # select and delete read the ID only

    def test_a_revoke_clears_the_switch_before_anything_that_can_fail_and_reads_no_package(self):
        handler = body(WEB, "void setLocationConsent()")
        revoke = handler.index("locationConsent().set(id.c_str(), false)")
        for later in ("smalltv::grantVerdict(", "g_themeMode.release(", "reply(404", "reply(503"):
            self.assertIn(later, handler)
            self.assertLess(revoke, handler.index(later), later)
        # the revoke ends the request: 500 when the index write fails (the switch is off in RAM all the same), else 200
        after = handler[revoke : handler.index("g_themeMode.release(")]
        self.assertIn("if (!updateIndex(", after)
        self.assertLess(after.index("if (!updateIndex("), after.index("reply(500"))
        self.assertLess(after.index("reply(500"), after.index("reply(200"))
        self.assertIn("return;", after)
        # the switch is off in RAM before the write is tried
        self.assertLess(after.index("locationConsent().set(id.c_str(), false)"), after.index("if (!updateIndex("))

    def test_a_grant_for_other_hosts_than_the_page_showed_is_a_409_and_changes_nothing(self):
        handler = body(WEB, "void setLocationConsent()")
        check = handler.index("case smalltv::GrantVerdict::HostsChanged:")
        # after the package was read, before the line is written and the switch set
        self.assertGreater(check, handler.index("smalltv::grantVerdict("))
        self.assertLess(check, handler.index("writeGrant(id, found)"))
        self.assertLess(check, handler.index("locationConsent().set(id.c_str(), true)"))
        answer = handler[check : handler.index("case smalltv::GrantVerdict::Ok:")]
        self.assertIn("reply(409", answer)
        self.assertIn("return;", answer)
        # the verdict compares the hosts of the package it read, after the check that the theme has any
        verdict = body(CATALOG, "inline GrantVerdict grantVerdict(")
        self.assertIn("if (summary->hosts != shown) return GrantVerdict::HostsChanged;", verdict)
        self.assertLess(verdict.index("GrantVerdict::NoLocation"), verdict.index("GrantVerdict::HostsChanged"))

    def test_a_grant_reads_the_package_and_refuses_a_theme_with_no_location_source(self):
        handler = body(WEB, "void setLocationConsent()")
        self.assertIn('case smalltv::GrantVerdict::NoLocation:\n      reply(400, F("This theme does not use the device location"));\n      return;', handler)
        self.assertIn('case smalltv::GrantVerdict::MemoryError:\n      reply(503, F("Not enough memory to check this theme; nothing was changed. Try again."));\n      return;', handler)
        self.assertIn('case smalltv::GrantVerdict::Invalid:\n      reply(400, F("Invalid installed theme"));\n      return;', handler)
        # the switch is set only after the package was read and has hosts
        # the line written has the switch on, and the set is changed only once it was written
        written = handler.index("writeGrant(id, found)")
        grant = handler.index("locationConsent().set(id.c_str(), true)")
        self.assertGreater(written, handler.index("case smalltv::GrantVerdict::Ok:"))
        self.assertGreater(grant, written)
        self.assertGreater(grant, handler.index("This theme does not use the device location"))
        self.assertGreater(grant, handler.index("smalltv::grantVerdict("))
        self.assertIn("reply(500", handler[written:grant])
        # the line is the one the install writes, with the switch on
        write = body(WEB, "bool writeGrant(")
        self.assertIn("info.consent = true;", write)
        self.assertIn("return updateIndex(id, &info);", write)
        self.assertLess(write.index("info.consent = true;"), write.index("updateIndex("))

    def test_the_hosts_compared_are_those_of_the_package_read_now_not_of_the_index(self):
        # The index line of a package can say other hosts than the package does (another tab replaced the file, or a
        # power cut came between the rename and the index write: tests/theme/test_location_route.cpp makes one), so the
        # grant takes the hosts from the package: the verdict reads it with Package::validate(), and neither the
        # verdict nor the handler before it reads the index.
        handler = body(WEB, "void setLocationConsent()")
        before = handler[: handler.index("smalltv::grantVerdict(")]
        verdict = body(CATALOG, "inline GrantVerdict grantVerdict(")
        for text in ("indexPath", "ThemeIndexReader", "fillFromIndex", "loadConsent"):
            self.assertNotIn(text, before)
            self.assertNotIn(text, verdict)
        self.assertIn("package.validate(*summary, error)", verdict)
        self.assertIn("summary->hosts", verdict)
        # and the file is read after the running theme was freed, as for the list
        self.assertLess(before.index("g_themeMode.release(UINT32_MAX)"), len(before))

    def test_the_summary_of_a_grant_is_not_on_the_loop_stack(self):
        # A summary in the frame of the verdict makes the grant 128 B deeper than the select (tests/theme/check_grant_stack.sh
        # measures the whole chain, and fails at that). The nothrow form (this core has no exceptions, and a plain new
        # that fails restarts the device) and the answer for a refusal are the 503 of a check that ran out of memory.
        verdict = body(CATALOG, "inline GrantVerdict grantVerdict(")
        self.assertIn("std::unique_ptr<ThemeSummary> summary(new (std::nothrow) ThemeSummary);", verdict)
        self.assertIn("if (!summary) return GrantVerdict::MemoryError;", verdict)
        self.assertNotIn("ThemeSummary summary;", verdict)
        self.assertNotIn("Theme theme;", verdict)
        self.assertLess(verdict.index("new (std::nothrow) ThemeSummary"), verdict.index("package.validate("))

    def test_the_index_is_written_with_the_changed_line_through_the_copy(self):
        self.assertRegex(WEB, r"copyThemeIndex\(from, sink, id\.c_str\(\), added, consentId, consent, allOff\)")


class FactoryResetTests(unittest.TestCase):
    def test_a_factory_reset_switches_every_consent_off_before_it_answers(self):
        handler = body(PORTAL, "static void handleFactory()")
        self.assertIn("#if WITH_THEME\n  themeLocationConsentOff();", handler)
        self.assertIn("#endif", handler[handler.index("themeLocationConsentOff();"):])
        # after the settings are wiped and before the settings are saved, the reply and the reboot
        self.assertLess(handler.index("factoryReset(*S);"), handler.index("themeLocationConsentOff();"))
        self.assertLess(handler.index("themeLocationConsentOff();"), handler.index("saveSettings(*S);"))
        self.assertLess(handler.index("themeLocationConsentOff();"), handler.index("server.send(200"))
        self.assertLess(handler.index("themeLocationConsentOff();"), handler.index("scheduleReboot("))

    def test_the_reset_clears_the_set_and_writes_the_index_with_every_switch_off(self):
        off = body(WEB, "void themeLocationConsentOff()")
        self.assertIn("g_themeMode.locationConsent().reset();", off)
        self.assertIn("updateIndex(\"\", nullptr, nullptr, false, true);", off)
        # the copy with `allOff` writes every line with the switch off
        catalog = (ROOT / "src/features/theme/ThemeCatalog.h").read_text()
        copy = body(catalog, "inline bool copyThemeIndex(")
        self.assertIn("if (allOff) entry.consent = false;", copy)
        # and it is declared where WebPortal.cpp reads it
        self.assertIn("void themeLocationConsentOff();", (ROOT / "src/features/theme/ThemeWeb.h").read_text())


class InstallAndDeleteTests(unittest.TestCase):
    def test_an_install_writes_a_line_without_the_switch_and_forgets_the_old_one(self):
        install = body(WEB, "void finishUpload()")
        # The parsed theme is gone by now (validateStaged() ends before the rename, #205): the ID is read from `entry`.
        self.assertIn("g_themeMode.forgetRefusal(entry.id.c_str())", install)   # ThemeMode drops the ID's switch there
        self.assertIn("updateIndex(entry.id.c_str(), &entry)", install)
        self.assertNotIn("consent", install)   # the new line is never made with a switch on
        # but with the hosts, so the list can show them: copied out of the summary that validate() gives, where it is still there
        staged = body(WEB, "bool validateStaged(")
        self.assertIn("entry.hosts = theme.hosts;", staged)
        self.assertNotIn("consent", staged)   # and the entry made there never carries a switch either

    def test_a_delete_drops_the_line_and_the_switch(self):
        delete = body(WEB, "void deleteTheme()")
        self.assertIn("g_themeMode.forgetRefusal(id.c_str())", delete)
        self.assertIn("updateIndex(id, nullptr)", delete)

    def test_forgetting_a_refusal_is_where_the_mode_drops_the_switch(self):
        header = (ROOT / "src/features/theme/ThemeMode.h").read_text()
        forget = body(header, "  void forgetRefusal(const char* id)", "\n  }\n")
        self.assertIn("locationConsent_.set(id, false)", forget)


class ListAndBootTests(unittest.TestCase):
    def test_the_set_is_filled_from_the_index_at_boot_before_the_routes_answer(self):
        begin = body(WEB, "void themeWebBegin(")
        self.assertIn("loadConsentFromIndex();", begin)
        self.assertLess(begin.index("loadConsentFromIndex();"), begin.index('web.on("/api/themes"'))
        load = body(WEB, "void loadConsentFromIndex()")
        self.assertIn("file.open(indexPath)", load)
        self.assertIn("loadConsent(file, g_themeMode.locationConsent())", load)

    def test_the_list_tells_the_answer_of_the_set(self):
        listing = body(WEB, "void listThemes()")
        self.assertIn("locationConsent().allowed(", listing)
        # the hosts come from the index line, or from the package when there is no line
        fill = body(WEB, "__attribute__((noinline)) uint32_t fillFromIndex(")
        self.assertIn("setHosts(line.hosts.c_str())", fill)
        # the list's check of a package is inspectListed(), which fills the row: the hosts of the package come from its summary
        inspect = body(WEB, "__attribute__((noinline)) bool inspectInto(")
        self.assertIn("smalltv::inspectListed(", inspect)
        listed = body(CATALOG, "inline bool inspectListed(")
        fill = body(CATALOG, "inline void fillListed(")
        self.assertIn("check->summary.hosts.c_str()", listed)
        self.assertIn("row.setHosts(hosts)", fill)

    def test_a_rewrite_of_the_index_from_the_list_keeps_hosts_and_switch(self):
        write = body(WEB, "__attribute__((noinline)) void writeIndex(")
        self.assertIn("entry.hosts = t.hosts()", write)
        self.assertIn("entry.consent = t.consent", write)


class FetchTests(unittest.TestCase):
    def test_the_consent_is_asked_before_the_location_is_read_or_the_url_is_filled(self):
        refresh = body(MODE, "void ThemeMode::refreshData(")
        asked = refresh.index("locationConsent_.allowed(")
        # the consent, then the location, and both before the request exists (before its copy of the source)
        self.assertLess(asked, refresh.index("hasLocation("))
        self.assertLess(asked, refresh.index("dataRequests_.start("))
        self.assertLess(asked, refresh.index("fillRequestUrl("))
        self.assertLess(asked, refresh.index("startThemeDataFetch("))
        self.assertIn("themeFetchNote(noConsent ? 4 : 3)", refresh)
        # only a source that sends the location needs it
        self.assertIn("sources[i].location", refresh[asked - 120 : asked + 10])
        # the id asked is the loaded theme's
        self.assertIn("locationConsent_.allowed(loadedId_.c_str())", refresh)

    def test_the_status_names_the_outcome(self):
        self.assertIn('"fetchLast\\":\\"noconsent\\""', STATUS)


if __name__ == "__main__":
    unittest.main()
