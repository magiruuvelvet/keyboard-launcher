import QtQuick

Item {
    id: row

    required property int row_height
    required property string text
    required property real row_opacity

    width: ListView.view.width
    height: row_height
    opacity: row.row_opacity

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: Theme.row_margin
        anchors.rightMargin: Theme.row_margin
        anchors.bottomMargin: Theme.diagnostic_gap
        color: Theme.bg_problem

        Rectangle {
            id: bar
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            width: Theme.diagnostic_bar
            color: Theme.problem_bar
        }

        // wraps like Theme::diagnostic_height measures
        Text {
            anchors.fill: parent
            anchors.leftMargin: Theme.diagnostic_bar
            leftPadding: Theme.diagnostic_padding_left
            rightPadding: Theme.diagnostic_padding_right
            topPadding: Theme.diagnostic_padding_v
            bottomPadding: Theme.diagnostic_padding_v
            textFormat: Text.PlainText
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            font: Theme.font_diagnostic
            color: Theme.fg_problem
            text: row.text
        }
    }
}
