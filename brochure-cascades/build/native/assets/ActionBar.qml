import bb.cascades 1.4

/*
 * Main browser action bar.
 *
 * BB10 Classic stock metrics (design-unit bucket 8):
 *   bar 80 px = 10du, action items 96 px = 12du, URL field 56 px = 7du.
 * Layout: [tabs] [back] [URL field........] [overflow]
 */
Container {
    id: actionBar

    property int tabCount: 1
    property bool canGoBack: false
    property bool loading: false
    property string urlText: ""

    signal tabsClicked()
    signal backClicked()
    signal overflowClicked()
    signal stopClicked()
    signal urlSubmitted(string url)

    horizontalAlignment: HorizontalAlignment.Fill
    background: Color.create("#262626")
    preferredHeight: ui.du(10)
    layout: DockLayout {}

    // Thin separator at the top edge.
    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Top
        preferredHeight: ui.px(1)
        background: Color.create("#101010")
    }

    // Pipe between the tabs button and the rest.
    Container {
        horizontalAlignment: HorizontalAlignment.Left
        verticalAlignment: VerticalAlignment.Center
        translationX: ui.du(12)
        preferredWidth: ui.px(2)
        preferredHeight: ui.du(7)
        background: Color.create("#26ffffff")
    }

    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Center
        layout: StackLayout {
            orientation: LayoutOrientation.LeftToRight
        }

        // Tabs
        Container {
            preferredWidth: ui.du(12)
            preferredHeight: ui.du(10)
            layout: DockLayout {}
            gestureHandler: TapHandler {
                onTapped: actionBar.tabsClicked()
            }
            ImageView {
                horizontalAlignment: HorizontalAlignment.Center
                verticalAlignment: VerticalAlignment.Center
                preferredWidth: ui.du(5)
                preferredHeight: ui.du(5)
                imageSource: "asset:///images/ic_tab.png"
            }
            Label {
                horizontalAlignment: HorizontalAlignment.Right
                verticalAlignment: VerticalAlignment.Top
                topMargin: ui.du(2)
                rightMargin: ui.du(1)
                text: actionBar.tabCount
                visible: actionBar.tabCount > 1
                textStyle {
                    color: Color.White
                    fontSize: FontSize.PointValue
                    fontSizeValue: 6
                }
            }
        }

        // Back
        Container {
            preferredWidth: actionBar.canGoBack ? ui.du(12) : ui.du(2)
            preferredHeight: ui.du(10)
            layout: DockLayout {}
            gestureHandler: TapHandler {
                onTapped: actionBar.backClicked()
            }
            ImageView {
                horizontalAlignment: HorizontalAlignment.Center
                verticalAlignment: VerticalAlignment.Center
                preferredWidth: ui.du(4)
                preferredHeight: ui.du(4)
                imageSource: "asset:///images/core_actionbar_icon_back.png"
                opacity: actionBar.canGoBack ? 1.0 : 0.35
            }
        }

        // URL field
        Container {
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Center
            rightMargin: ui.du(1)
            layout: DockLayout {}

            Container {
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Center
                preferredHeight: ui.du(7)
                background: Color.create("#1c1c1c")
                borderColor: Color.create("#4a4a4a")
                borderWidth: ui.px(1)

                TextField {
                    id: urlField
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Center
                    backgroundVisible: false
                    hintText: "Type search or address"
                    text: actionBar.urlText
                    inputMode: TextFieldInputMode.Url
                    onSubmit: actionBar.urlSubmitted(text)
                }
            }

            // Stop button while loading
            Container {
                horizontalAlignment: HorizontalAlignment.Right
                verticalAlignment: VerticalAlignment.Center
                rightMargin: ui.du(1)
                preferredWidth: ui.du(5)
                preferredHeight: ui.du(5)
                visible: actionBar.loading
                gestureHandler: TapHandler {
                    onTapped: actionBar.stopClicked()
                }
                ImageView {
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    imageSource: "asset:///images/cs_close.png"
                }
            }
        }

        // Overflow
        Container {
            preferredWidth: ui.du(12)
            preferredHeight: ui.du(10)
            layout: DockLayout {}
            gestureHandler: TapHandler {
                onTapped: actionBar.overflowClicked()
            }
            ImageView {
                horizontalAlignment: HorizontalAlignment.Center
                verticalAlignment: VerticalAlignment.Center
                preferredWidth: ui.du(4)
                preferredHeight: ui.du(4)
                imageSource: "asset:///images/core_actionbar_icon_actionoverflow.png"
            }
        }
    }

    function setUrl(url) {
        urlText = url || "";
        urlField.text = urlText;
    }
}
