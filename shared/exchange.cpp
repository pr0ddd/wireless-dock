// SPDX-License-Identifier: GPL-3.0-only
#include "exchange.hpp"
#include <QApplication>
#include <QClipboard>
#include <QBuffer>
#include <QDir>
#include <QDragEnterEvent>
#include <QImageReader>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUuid>

namespace wd::desk {
namespace {
constexpr int chunk=96*1024;
constexpr int clipboardLimit=32*1024*1024;
constexpr int maxPixels=24*1024*1024;
bool localImage(QSize size){return size.isValid() && !size.isEmpty() && qint64(size.width())*size.height()<=maxPixels;}
bool safeClipboard(const QMimeData* data){
    if(!data || data->hasUrls()) return false;
    for(const auto& type:data->formats()){
        const auto key=type.toLower();
        if(key.contains("concealed") || key.contains("transient") || key.contains("password") ||
           key.contains("excludeclipboard") || key.contains("canincludeinclipboardhistory")) return false;
    }
    return true;
}
}
Exchange::Exchange(Send transmit,QString directory):folder(directory),send(std::move(transmit)){
    if(folder.isEmpty()){
        const auto root=QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if(!root.isEmpty()) folder=QDir(root).filePath("Wireless Dock");
    }
    for(auto timer:{&upload,&download,&guard}) timer->setSingleShot(true);
    connect(&upload,&QTimer::timeout,this,[this]{ step(); });
    connect(&guard,&QTimer::timeout,this,[this]{ sent(false); });
    connect(&download,&QTimer::timeout,this,[this]{ clearIncoming(); });
    connect(QApplication::clipboard(),&QClipboard::dataChanged,this,[this]{if(allowClipboard) changed=true;});
}
void Exchange::baseline(){changed=false;revision=allowClipboard && clipboardRevision ? clipboardRevision() : 0;}
void Exchange::reset(){
    allowClipboard=allowFiles=changed=false;
    queue.clear();source.close();job={};current.clear();upload.stop();guard.stop();
    clearIncoming();
}
void Exchange::enable(bool clipboard,bool files){
    if(allowClipboard==clipboard && allowFiles==files) return;
    reset();allowClipboard=clipboard;allowFiles=files;baseline();
}
bool Exchange::validName(const QString& name){
    static const QRegularExpression device(R"(^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\.|$))",QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression unsafe(R"([\\/:*?"<>|\x00-\x1f])");
    return !name.isEmpty() && name.size()<=255 && !name.startsWith('.') && name.trimmed()==name &&
           !name.endsWith('.') && !unsafe.match(name).hasMatch() && !device.match(name).hasMatch();
}
void Exchange::pushClipboard(bool force){
    if(!allowClipboard || (!force && (clipboardRevision ? clipboardRevision()==revision : !changed))) return;
    baseline();
    const auto* data=QApplication::clipboard()->mimeData();
    if(!safeClipboard(data)) return;
    Job j;
    if(data->hasImage()){
        const auto image=QApplication::clipboard()->image();
        if(!localImage(image.size())) return;
        QBuffer out(&j.data);
        if(!out.open(QIODevice::WriteOnly) || !image.save(&out,"PNG")) return;
        j.kind="png";
    }else if(data->hasText()){
        j.data=data->text().toUtf8();
        j.kind="text";
    }
    if(j.data.isEmpty() || j.data.size()>clipboardLimit) return;
    if(j.data.size()<=chunk){
        send({{"op","pasteboard"},{"kind",j.kind},{"data",QString::fromLatin1(j.data.toBase64())}});
        return;
    }
    queue.prepend(std::move(j));next();
}
void Exchange::sendFiles(const QStringList& paths){
    if(!allowFiles) return;
    for(const auto& path:paths){
        QFileInfo f(path);
        if(f.isFile() && !f.isSymLink() && validName(f.fileName()) && f.isReadable())
            queue.enqueue({path,"file",{}});
        else if(notify) notify("Only regular files can be sent");
    }
    next();
}
void Exchange::next(){
    if(!current.isEmpty() || queue.isEmpty()) return;
    job=queue.dequeue();offset=0;
    current=QUuid::createUuid().toString(QUuid::WithoutBraces);
    if(job.kind=="file"){
        source.setFileName(job.path);
        if(QFileInfo(source).isSymLink() || !source.open(QIODevice::ReadOnly)) return sent(false);
        total=source.size();
    }else total=job.data.size();
    guard.start(15000);
    if(!send({{"op","offer"},{"id",current},{"kind",job.kind},{"name",QFileInfo(job.path).fileName()},
              {"size",QString::number(total)}})) sent(false);
}
void Exchange::sent(bool success){
    guard.stop();upload.stop();source.close();current.clear();
    if(notify && (job.kind=="file" || !success)) notify(success ? "File sent" : "Transfer cancelled");
    job={};
    QTimer::singleShot(0,this,[this]{next();});
}
void Exchange::step(){
    if(current.isEmpty()) return;
    guard.start(15000);
    if(offset==total){
        if(!send({{"op","finish"},{"id",current}})) sent(false);
        return;
    }
    const auto size=qMin<qint64>(total-offset,chunk);
    const auto data=job.kind=="file" ? source.read(size) : job.data.mid(offset,size);
    if(data.size()!=size) return sent(false);
    offset+=size;
    if(!send({{"op","part"},{"id",current},{"data",QString::fromLatin1(data.toBase64())}})) sent(false);
}
void Exchange::clearIncoming(){
    download.stop();file.reset();receiving.clear();buffer.clear();name.clear();kind.clear();expected=written=0;
}
bool Exchange::accept(const QJsonObject& m){
    kind=m["kind"].toString();
    bool ok=false;
    expected=m["size"].toString().toLongLong(&ok);
    if(!ok || expected<0) return false;
    if(kind!="file") return allowClipboard && (kind=="png" || kind=="text") && expected>0 && expected<=clipboardLimit;
    name=m["name"].toString();
    if(!allowFiles || !validName(name) || folder.isEmpty() || QFileInfo(folder).isSymLink() ||
       !QDir().mkpath(folder) || QStorageInfo(folder).bytesAvailable()<expected) return false;
    file=std::make_unique<QTemporaryFile>(QDir(folder).filePath(".incoming-XXXXXX"));
    return file->open();
}
static bool paste(const QString& kind,const QByteArray& buffer){
    if(buffer.isEmpty()) return false;
    if(kind=="text") QApplication::clipboard()->setText(QString::fromUtf8(buffer));
    else if(kind=="png"){
        QBuffer bytes;
        bytes.setData(buffer);bytes.open(QIODevice::ReadOnly);
        QImageReader reader(&bytes,"png");
        reader.setAutoDetectImageFormat(false);
        if(!localImage(reader.size())) return false;
        const auto image=reader.read();
        if(image.isNull()) return false;
        QApplication::clipboard()->setImage(image);
    }else return false;
    return true;
}
bool Exchange::finish(){
    if(written!=expected) return false;
    if(kind!="file"){
        bool ok=allowClipboard && paste(kind,buffer);
        if(ok) baseline();
        return ok;
    }
    if(!allowFiles || !file || !file->flush()) return false;
    file->close();
    const QFileInfo original(name);
    QString target=name;
    for(int n=2;QFileInfo::exists(QDir(folder).filePath(target));++n){
        target=original.completeBaseName()+" ("+QString::number(n)+")";
        if(!original.suffix().isEmpty()) target+="."+original.suffix();
    }
    if(!file->rename(QDir(folder).filePath(target))) return false;
    file->setAutoRemove(false);
    if(notify) notify("Saved to Downloads / Wireless Dock");
    return true;
}
bool Exchange::receive(const QJsonObject& m){
    const auto op=m["op"].toString(),id=m["id"].toString();
    if(op=="pasteboard"){
        if(allowClipboard && m["data"].toString().size()<=chunk*2 &&
           paste(m["kind"].toString(),QByteArray::fromBase64(m["data"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors))) baseline();
        return true;
    }
    if(id.isEmpty() || id.size()>40) return false;
    if(op=="ack" || op=="done" || op=="cancel"){
        if(id!=current) return true;
        if(op=="ack"){
            if(m["offset"].toString()!=QString::number(offset)) return sent(false),true;
            upload.start(0);
        }else sent(op=="done" && offset==total);
        return true;
    }
    if(op!="offer" && op!="part" && op!="finish") return false;
    bool ok=false;
    if(op=="offer"){
        clearIncoming();
        receiving=id;
        ok=accept(m);
    }else if(id!=receiving) return true;
    else if(op=="part"){
        const auto bytes=QByteArray::fromBase64(m["data"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
        if(!bytes.isEmpty() && bytes.size()<=chunk && bytes.size()<=expected-written){
            if(kind=="file") ok=file && file->write(bytes)==bytes.size();
            else {buffer.append(bytes);ok=true;}
            if(ok) written+=bytes.size();
        }
    }else ok=finish();
    const bool done=op=="finish";
    auto reply=QJsonObject{{"op",ok ? (done ? "done" : "ack") : "cancel"},{"id",id},{"offset",QString::number(written)}};
    if(done || !ok) clearIncoming();
    else download.start(15000);
    send(reply);
    return true;
}
DropShelf::DropShelf(Exchange& channel,QString destination)
    :QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::WindowDoesNotAcceptFocus),
     exchange(channel),label("Drop files to "+destination){
    setAttribute(Qt::WA_ShowWithoutActivating);setAttribute(Qt::WA_TranslucentBackground);
    setAcceptDrops(true);resize(292,56);
    fade.setSingleShot(true);connect(&fade,&QTimer::timeout,this,&QWidget::hide);
}
void DropShelf::updateDrag(bool dragging,QRect screen){
    if(!exchange.available()){tracking=false;hide();return;}
    if(!dragging || screen.isEmpty()){tracking=false;if(!fade.isActive()) hide();return;}
    if(!tracking){tracking=true;dragStart=QCursor::pos();return;}
    if(!isVisible() && (QCursor::pos()-dragStart).manhattanLength()<10) return;
    if(!status.isEmpty()) {fade.stop();status.clear();update();}
    move(screen.center().x()-width()/2,screen.top()+42);
    if(!isVisible()) show();
}
void DropShelf::message(QString text,QRect screen){
    if(screen.isEmpty()) return;
    status=text;move(screen.center().x()-width()/2,screen.top()+42);show();update();fade.start(2200);
}
void DropShelf::paintEvent(QPaintEvent*){
    QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor("#102735"));p.setPen(QColor("#76dfff"));p.drawRoundedRect(rect().adjusted(1,1,-1,-1),14,14);
    p.drawText(rect(),Qt::AlignCenter,status.isEmpty() ? label : status);
}
void DropShelf::dragEnterEvent(QDragEnterEvent* e){
    if(exchange.available() && e->mimeData()->hasUrls() && e->possibleActions().testFlag(Qt::CopyAction)){
        e->setDropAction(Qt::CopyAction);e->accept();
    }
}
void DropShelf::dropEvent(QDropEvent* e){
    if(!exchange.available() || !e->possibleActions().testFlag(Qt::CopyAction)) return;
    QStringList paths;
    for(const auto& u:e->mimeData()->urls()) if(u.isLocalFile() && u.host().isEmpty()) paths<<u.toLocalFile();
    if(paths.isEmpty()) return;
    e->setDropAction(Qt::CopyAction);e->accept();hide();
    exchange.sendFiles(paths);
}
}
