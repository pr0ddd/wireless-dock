// SPDX-License-Identifier: GPL-3.0-only
#include "exchange.hpp"
#include <QApplication>
#include <QDragEnterEvent>
#include <QEventLoop>
#include <QMimeData>
#include <QTemporaryDir>
#include <QWindow>
#include <cstdio>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "line %d: %s\n",__LINE__,#test);return 1; } } while (false)

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM","offscreen");
    QApplication app(argc,argv);
    {
        wd::desk::DropFrame frame;
        frame.destination="Windows";
        frame.elapsedMs=500;
        auto width=[&]{
            QImage canvas(frame.width*4,frame.height*4,QImage::Format_ARGB32_Premultiplied);
            canvas.fill(Qt::transparent);
            QPainter p(&canvas);
            p.scale(4.,4.);
            wd::desk::paintDropFrame(p,frame);
            p.end();
            int left=canvas.width(), right=-1;
            for (int i=0;i<canvas.width();++i) if (canvas.pixelColor(i,canvas.height()/2).alpha()>120) {
                left=qMin(left,i); right=qMax(right,i);
            }
            if (right<0 || qAbs(left+right+1-canvas.width())>1) return -1;
            return right-left+1;
        };
        auto previous=width();
        CHECK(previous>0);
        frame.transition(wd::desk::DropPhase::Sending,{},app.font());
        CHECK(width()==previous);
        frame.elapsedMs=80;
        previous=width();
        frame.transition(wd::desk::DropPhase::Success,"File sent",app.font());
        CHECK(width()==previous);
        for (int ms=0; ms<310; ms+=10) {
            frame.elapsedMs=ms;
            const auto current=width();
            CHECK(current>0 && current<=previous && previous-current<30);
            previous=current;
        }
        frame.animate=false;
        frame.elapsedMs=0;
        CHECK(previous==width());
    }
    QTemporaryDir directory;
    QFile doc(directory.filePath("note.txt"));
    CHECK(directory.isValid() && doc.open(QIODevice::WriteOnly));
    doc.write("sample"); doc.close();
    QList<QJsonObject> messages;
    wd::desk::Exchange channel([&](QJsonObject m){messages << m;return true;}, directory.path());
    wd::desk::DropShelf shelf(channel,"Windows");
    auto wait=[](int ms){
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    const QRect screen(QCursor::pos()-QPoint(500,10),QSize(1001,700));
    auto enter=[&](QMimeData& data,Qt::DropAction effect=Qt::CopyAction){
        QDragEnterEvent event(QPoint(150,20),effect,&data,Qt::LeftButton,Qt::NoModifier);
        app.sendEvent(&shelf,&event);
        return event.isAccepted();
    };
    auto drop=[&](QMimeData& data){
        QDropEvent event(QPointF(150,20),Qt::CopyAction,&data,Qt::LeftButton,Qt::NoModifier);
        app.sendEvent(&shelf,&event);
        return event.isAccepted();
    };
    shelf.updateDrag(true,screen);
    CHECK(!shelf.isVisible());
    channel.enable(false,true);
    shelf.updateDrag(true,screen.translated(0,-400));
    CHECK(!shelf.isVisible());
    shelf.updateDrag(true,screen);
    QMimeData text,url,file,folder;
    text.setText("text"); url.setUrls({QUrl("https://example.com")});
    folder.setUrls({QUrl::fromLocalFile(directory.path())});
    file.setUrls({QUrl::fromLocalFile(doc.fileName())});
    CHECK(!enter(text) && !enter(url) && !enter(folder) && !enter(file,Qt::MoveAction));
    wait(340);
    CHECK(!shelf.acceptingFiles() && messages.isEmpty());
    CHECK(enter(file) && !shelf.acceptingFiles());
    CHECK(!drop(file) && messages.isEmpty());
    shelf.updateDrag(true,screen);
    CHECK(enter(file));
    QDragLeaveEvent leave;
    app.sendEvent(&shelf,&leave);
    wait(340);
    CHECK(!shelf.acceptingFiles());
    CHECK(enter(file));
    wait(370);
    CHECK(shelf.acceptingFiles() && messages.isEmpty());
    channel.enable(false,false);
    CHECK(!drop(file) && messages.isEmpty());
    channel.enable(false,true);
    shelf.setMotion(false);
    shelf.updateDrag(true,screen);
    CHECK(enter(file));
    wait(360);
    CHECK(shelf.acceptingFiles() && drop(file));
    CHECK(messages.size()==1 && messages.first()["op"]=="offer" && messages.first()["name"]=="note.txt");
    CHECK(!shelf.acceptingFiles() && shelf.windowHandle()->flags().testFlag(Qt::WindowTransparentForInput));
    shelf.setMotion(true);
    shelf.message("File sent",screen);
    CHECK(shelf.isVisible());
    wait(1250);
    CHECK(!shelf.isVisible());
    shelf.updateDrag(true,screen);
    CHECK(enter(file));
    wait(550);
    CHECK(shelf.acceptingFiles());
    auto still=shelf.grab().toImage();
    wait(95);
    CHECK(still==shelf.grab().toImage());
    QDragLeaveEvent exit;
    app.sendEvent(&shelf,&exit);
    wait(200);
    CHECK(!shelf.isVisible() && messages.size()==1);
}
