#pragma once
#include <obs.h>
#include <QByteArray>
#include <QString>
namespace jkps {
constexpr size_t max_skin_bytes=24*1024*1024;
QByteArray export_skin(obs_data_t* settings,QString& error);
bool import_skin(const QByteArray& bytes,const QString& asset_directory,obs_data_t* target,QString& error);
bool skin_dialog(obs_source_t* source,bool importing,const char* asset_directory);
}
