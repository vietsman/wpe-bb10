import bb.cascades 1.4

/*
 * Mini action bar.
 *
 * Compact URL strip shown in place of the main action bar.  Text only: the
 * security state, the URL and a shutter handle.  Tapping it restores the
 * main action bar.
 */
Container {
    id: miniBar

    property bool secure: false
    property string urlText: ""

    signal expandRequested()

    horizontalAlignment: HorizontalAlignment.Fill
    verticalAlignment: VerticalAlignment.Bottom
    background: Color.create("#262626")
    preferredHeight: ui.du(6)
    layout: DockLayout {}
    gestureHandlers: [
        TapHandler {
            onTapped: miniBar.expandRequested()
        }
    ]

    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Center
        leftPadding: ui.du(2)
        rightPadding: ui.du(2)
        layout: StackLayout {
            orientation: LayoutOrientation.LeftToRight
        }

        Label {
            verticalAlignment: VerticalAlignment.Center
            text: miniBar.secure ? "Secure" : "Warning"
            textStyle {
                color: miniBar.secure ? Color.create("#8ac34a") : Color.create("#e0a030")
                fontSize: FontSize.PointValue
                fontSizeValue: 5
            }
        }

        Label {
            verticalAlignment: VerticalAlignment.Center
            horizontalAlignment: HorizontalAlignment.Fill
            leftMargin: ui.du(1)
            text: miniBar.urlText
            textStyle {
                color: Color.create("#f0f0f0")
                fontSize: FontSize.PointValue
                fontSizeValue: 6
            }
        }

        Container {
            verticalAlignment: VerticalAlignment.Center
            preferredWidth: ui.du(2)
            preferredHeight: ui.du(4)
            background: Color.create("#4a4a4a")
        }
    }


}
