#pragma once
#include <QtCore>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
inline QString toWslPath(QString path){
 path=QDir::fromNativeSeparators(path);
 if(path.startsWith("//wsl.localhost/",Qt::CaseInsensitive)||path.startsWith("//wsl$/",Qt::CaseInsensitive)){int start=path.indexOf('/',2),end=path.indexOf('/',start+1);if(end>=0)return path.mid(end);}
#ifdef Q_OS_WIN
 // SUBST drives are a Windows alias, not independently mounted WSL drives.
 for(int i=0;i<8&&path.size()>2&&path[1]==':';++i){
  wchar_t target[32768];auto drive=path.left(2).toStdWString();
  if(!QueryDosDeviceW(drive.c_str(),target,32768))break;
  QString physical=QString::fromWCharArray(target);
  if(!physical.startsWith("\\??\\"))break;
  path=QDir::fromNativeSeparators(physical.mid(4)+path.mid(2));
 }
#endif
 if(path.size()>2&&path[1]==':')return "/mnt/"+path.left(1).toLower()+path.mid(2);
 return path;
}
inline QString fromWslPath(QString path,QString distro){
#ifdef Q_OS_WIN
 if(path.startsWith("/mnt/")&&path.size()>6&&path[6]=='/')return path.mid(5,1).toUpper()+":"+path.mid(6);
 if(path.startsWith('/'))return "//wsl.localhost/"+distro+path;
#endif
 return path;
}
