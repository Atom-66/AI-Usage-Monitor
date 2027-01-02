#!/usr/bin/env python3
"""Static regression checks for the Plasma 6 applet package.

The headless CI host has no Plasma runtime, so these checks guard against
Plasma 5-only QML types and metadata that would fail when plasmashell loads
the applet.
"""
import json
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
pkg = root / "plasma-applet" / "package"
main_qml = (pkg / "contents/ui/main.qml").read_text()
metadata = json.loads((pkg / "metadata.json").read_text())
config_qml = (pkg / "contents/ui/configGeneral.qml").read_text() if (pkg / "contents/ui/configGeneral.qml").exists() else (pkg / "contents/config/configGeneral.qml").read_text()

errors = []

if metadata.get("KPackageStructure") != "Plasma/Applet":
    errors.append("metadata KPackageStructure must be Plasma/Applet")
if metadata.get("X-Plasma-API-Minimum-Version") != "6.0":
    errors.append("metadata must require Plasma 6 (X-Plasma-API-Minimum-Version 6.0)")
if "X-Plasma-MainScript" in metadata:
    errors.append("metadata must not contain legacy X-Plasma-MainScript")
if metadata.get("KPlugin", {}).get("Id") != "io.github.atom66.aiusagemonitor":
    errors.append("unexpected applet plugin id")

for forbidden in (
    "PlasmaExtras.ScrollArea",
    "import org.kde.plasma.extras",
    "import org.kde.plasma.components 2",
    "org.kde.plasma.components 2.0",
    "org.kde.plasma.core 2",
    "PlasmaCore.IconItem",
    "PlasmaExtras.Heading",
    "PlasmaComponents3.ToolTip.text:",
):
    if forbidden in main_qml:
        errors.append(f"Plasma 5-only QML found: {forbidden}")

if not main_qml.lstrip().startswith("import QtQuick"):
    errors.append("main.qml must start with QtQuick imports")
if "PlasmoidItem {" not in main_qml:
    errors.append("main.qml root must be PlasmoidItem")
if "PlasmaComponents3.ScrollView" not in main_qml:
    errors.append("main.qml must use PlasmaComponents3.ScrollView for scrollable content")
if "Kirigami.Icon" not in main_qml:
    errors.append("main.qml must use Kirigami.Icon (Plasma 6)")
if "Plasmoid.internalAction(\"configure\")" in main_qml or "Plasmoid.action(\"configure\")" in main_qml:
    errors.append("applet buttons must open AI Usage Monitor settings, not the Plasma applet configuration action")
if "function openAppSettings(" not in main_qml or "aium-app --settings" not in main_qml:
    errors.append("applet settings buttons must launch aium-app --settings")
if "--settings-provider " not in main_qml or "openProviderSettings(modelData.id)" not in main_qml:
    errors.append("applet provider action must open that provider's configuration in AI Usage Monitor")
if "openAppSettings(0, \"\")" not in main_qml:
    errors.append("applet header settings and Add provider buttons must open AI Usage Monitor integrations")
if "PlasmaComponents3.ToolTip {" not in main_qml:
    errors.append("header tool buttons must provide PlasmaComponents3.ToolTip children")
if "preferredRepresentation:" not in main_qml:
    errors.append("main.qml must declare preferredRepresentation")
if "implicitHeight: mainCol.implicitHeight" not in main_qml or "Layout.preferredHeight: implicitHeight" not in main_qml:
    errors.append("full representation must size itself to its content (no fixed panel height)")
if "Layout.preferredHeight: 560" in main_qml:
    errors.append("full representation must not use a fixed 560px height")
if "displayPercentLabel(modelData)" not in main_qml:
    errors.append("applet percentage label must reflect used/remaining setting")
if "QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff" not in main_qml:
    errors.append("smart popup scroll area must disable the horizontal scrollbar")
if "function needsAction(" not in main_qml or "root.openProviderSettings(modelData.id)" not in main_qml:
    errors.append("failed/unauthorized providers must expose a direct configure action")
if "Plasmoid.availableScreenRect" not in main_qml or "Layout.maximumHeight: maxPopupHeight" not in main_qml:
    errors.append("popup height must be capped to the available screen work area")
if "lastSync.substring(" in main_qml or '" UTC"' in main_qml:
    errors.append("last sync time must be converted to local time, not sliced/displayed as UTC")
if 'import "timeformat.js" as TimeFormat' not in main_qml or "TimeFormat.formatLocalTime(root.snapshot.lastSync)" not in main_qml:
    errors.append("last sync time must use TimeFormat.formatLocalTime")
if 'import "appletutil.js" as AppletUtil' not in main_qml or 'import "limitnames.js" as LimitNames' not in main_qml:
    errors.append("applet must use the shared appletutil.js helpers and generated limitnames.js map")
if "function t(en, pl)" not in main_qml or "root.isPolish()" not in main_qml:
    errors.append("applet t() must use the application language with Qt.locale fallback")
if 'Qt.locale().name.toLowerCase().indexOf("pl")' in main_qml:
    errors.append("applet must not decide its language directly from Qt.locale()")
if 'root.appLanguage = String(obj.language || "").toLowerCase()' not in main_qml:
    errors.append("applet must take its language from the applet payload")
if "AppletUtil.panelPercent(" not in main_qml or "AppletUtil.panelLabel(" not in main_qml:
    errors.append("panel/tooltip percentage must follow the used/remaining mode through AppletUtil.panelPercent/panelLabel")
if "return l ? l.text : \"\"" not in main_qml or "root.colorFor(l.usedPercent)" not in main_qml:
    errors.append("panel compact representation must show the mode-aware percent and color by used percent")
if "return l.limitName + \": \" + l.label;" not in main_qml:
    errors.append("panel tooltip must include the readable used/remaining label")
if "substring(0, 10)" in main_qml or "String(s.renewsAt).substring(" in main_qml:
    errors.append("subscription renewal date must be formatted locally, not sliced from UTC")
if "TimeFormat.formatLocalDate(s.renewsAt)" not in main_qml:
    errors.append("subscription renewal date must use TimeFormat.formatLocalDate")
if not (pkg / "contents/ui/appletutil.js").exists() or not (pkg / "contents/ui/limitnames.js").exists():
    errors.append("applet helper modules appletutil.js/limitnames.js must exist")
if "function subscriptionLine(" not in main_qml:
    errors.append("subscriptionLine helper must remain defined in main.qml")
if 'property string snapshotCommand: "aium-ctl applet-json"' not in main_qml:
    errors.append("applet must poll the lightweight aium-ctl applet-json payload")
if "aium-ctl snapshot --json" in main_qml:
    errors.append("applet must not use the full direct-capable snapshot command")
if 'property string refreshCommand: "aium-ctl refresh --no-direct"' not in main_qml:
    errors.append("applet manual refresh must not fall back to a direct provider refresh")
if "requestWatchdog" not in main_qml or "requestPending" not in main_qml or "failedRequests" not in main_qml:
    errors.append("applet polling must guard against overlapping requests and back off on failures")
if "text === root.lastPayload" not in main_qml or "root.lastPayloadKey" not in main_qml:
    errors.append("applet must skip reparsing/rebuilding on unchanged snapshots")
if "running: root.expanded" not in main_qml:
    errors.append("applet countdown timer must only run while the popup is expanded")
if "root.countdownTick;" in main_qml.split("fullRepresentation:", 1)[0]:
    errors.append("panel/tooltip bindings must not be re-evaluated by the popup countdown timer")
for key in ("showPercentInPanel", "showRemaining", "pinned", "providerId", "limitId"):
    if key not in config_qml or key not in main_qml:
        errors.append(f"config key {key} missing from configGeneral.qml or main.qml")

try:
    tree = ET.parse(pkg / "contents/config/main.xml")
    names = {e.attrib.get("name") for e in tree.getroot().iter() if e.tag.endswith("entry")}
    for key in ("showPercentInPanel", "showRemaining", "pinned", "providerId", "limitId"):
        if key not in names:
            errors.append(f"config key {key} missing from main.xml")
except ET.ParseError as exc:
    errors.append(f"main.xml parse error: {exc}")

# Basic delimiter balance check (catches truncated QML files).
for open_ch, close_ch in (("{", "}"), ("(", ")")):
    if main_qml.count(open_ch) != main_qml.count(close_ch):
        errors.append(f"unbalanced {open_ch}{close_ch} in main.qml")

if errors:
    print("Applet QML checks failed:")
    for e in errors:
        print(" -", e)
    sys.exit(1)
print("Plasma 6 applet static checks passed")
