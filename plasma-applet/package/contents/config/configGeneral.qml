import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.plasmoid

Kirigami.FormLayout {
    id: page

    property alias cfg_showPercentInPanel: showPercent.checked
    property alias cfg_showRemaining: showRemaining.checked
    property alias cfg_pinned: pinned.checked
    property alias cfg_providerId: providerField.text
    property alias cfg_limitId: limitField.text

    QQC2.CheckBox {
        id: showPercent
        Kirigami.FormData.label: i18n("Panel:")
        text: i18n("Show selected limit percentage next to the icon")
    }
    QQC2.CheckBox {
        id: showRemaining
        text: i18n("Show remaining instead of used limits")
    }
    QQC2.CheckBox {
        id: pinned
        text: i18n("Keep popup pinned open")
    }
    QQC2.TextField {
        id: providerField
        Kirigami.FormData.label: i18n("Provider ID:")
        placeholderText: i18n("e.g. opencode-go (empty = first available)")
    }
    QQC2.TextField {
        id: limitField
        Kirigami.FormData.label: i18n("Limit ID:")
        placeholderText: i18n("e.g. opencode-weekly (empty = first limit)")
    }
    PlasmaComponents3.Label {
        text: i18n("Provider accounts, API keys, thresholds and budgets are configured in the AI Usage Monitor settings window.")
        wrapMode: Text.WordWrap
        font: Kirigami.Theme.smallFont
        opacity: 0.75
    }
}
