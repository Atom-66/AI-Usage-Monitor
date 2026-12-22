import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.plasmoid

Kirigami.FormLayout {
    id: page
    function tr(en, pl) { return Qt.locale().name.toLowerCase().indexOf("pl") >= 0 ? pl : en }

    property alias cfg_showPercentInPanel: showPercent.checked
    property alias cfg_showRemaining: showRemaining.checked
    property alias cfg_pinned: pinned.checked
    property alias cfg_providerId: providerField.text
    property alias cfg_limitId: limitField.text

    QQC2.CheckBox {
        id: showPercent
        Kirigami.FormData.label: tr("Panel:", "Panel:")
        text: tr("Show selected limit percentage next to the icon", "Pokazuj procent wybranego limitu przy ikonie")
    }
    QQC2.CheckBox {
        id: showRemaining
        text: tr("Show remaining instead of used limits", "Pokazuj pozostałe zamiast wykorzystanych limitów")
    }
    QQC2.CheckBox {
        id: pinned
        text: tr("Keep popup pinned open", "Utrzymuj panel przypięty")
    }
    QQC2.TextField {
        id: providerField
        Kirigami.FormData.label: tr("Provider ID:", "ID dostawcy:")
        placeholderText: tr("e.g. opencode-go (empty = first configured)", "np. opencode-go (puste = pierwszy skonfigurowany)")
    }
    QQC2.TextField {
        id: limitField
        Kirigami.FormData.label: tr("Limit ID:", "ID limitu:")
        placeholderText: tr("e.g. opencode-weekly (empty = first limit)", "np. opencode-weekly (puste = pierwszy limit)")
    }
    PlasmaComponents3.Label {
        text: tr("Accounts, API keys, budgets and notifications are configured in the AI Usage Monitor settings window.",
                 "Konta, klucze API, budżety i powiadomienia konfiguruje się w oknie ustawień AI Usage Monitor.")
        wrapMode: Text.WordWrap
        font: Kirigami.Theme.smallFont
        opacity: 0.75
    }
}
