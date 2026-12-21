#include <bb/cascades/Application>
#include <bb/cascades/QmlDocument>
#include <bb/cascades/AbstractPane>

#include <QDebug>

using namespace bb::cascades;

int main(int argc, char** argv)
{
    Application app(argc, argv);

    QmlDocument* qml = QmlDocument::create("asset:///main.qml").parent(&app);
    if (qml->hasErrors()) {
        qWarning() << "Brochure chrome QML errors:" << qml->errors();
        return 1;
    }
    AbstractPane* root = qml->createRootObject<AbstractPane>();
    if (!root) {
        qWarning() << "Brochure chrome: root object creation failed";
        return 1;
    }
    app.setScene(root);
    return Application::exec();
}
