#include "skin_pack.hpp"
#include "svg_settings.hpp"
#include "layout.hpp"
#include <QApplication>
#include <QFileInfo>
#include <QMessageBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QSaveFile>
#include <QDir>
#include <QThread>
#include <map>
#include <set>
namespace jkps {
namespace {
constexpr const char* strings[]={"keys","positions","key_colors","style","font","trail_direction","animation","trail_fx","companion_deck"};
constexpr const char* booleans[]={"stats","counts","show_keys","graph","rhythm","rhythm_holds","trail_fade"};
constexpr const char* integers[]={"columns","key_width","key_height","trail_height","trail_ms","gap","radius","idle","active","ink","background","graph_height","graph_seconds","graph_color","release_ms","animation_ms","animation_strength","trail_strength","trail_density","key_font_size","rhythm_seconds","rhythm_row","reference_bpm","subdivision"};
bool known(const QString& key,const auto& names){
  for(auto* name:names)if(key==QLatin1String(name))return true;
  return false;
}
bool fail(QString& error,const QString& why){error=why;return false;}
QByteArray hash_bytes(const QByteArray& bytes){return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();}
bool save_bytes(const QString& path,const QByteArray& bytes){
  QSaveFile f(path);
  return f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size() && f.commit();
}
}
QByteArray export_skin(obs_data_t* settings,QString& error){
  error.clear();QJsonObject visual;
  // Include only explicitly supported presentation settings, even if other fields exist.
  auto effective=QJsonDocument::fromJson(QByteArray(obs_data_get_json_with_defaults(settings))).object();
  for(auto* key:strings)if(effective.contains(key))visual.insert(key,effective.value(key));
  for(auto* key:booleans)if(effective.contains(key))visual.insert(key,effective.value(key));
  for(auto* key:integers)if(effective.contains(key))visual.insert(key,effective.value(key));
  auto bindings=parse_bindings(obs_data_get_string(settings,"keys"));
  auto specs=read_svg_settings(settings,bindings);
  QJsonObject assets;QJsonArray art;size_t total=0;
  std::map<std::string,QString> paths;
  auto embed=[&](const std::string& path)->QString{
    if(path.empty())return {};
    if(auto it=paths.find(path);it!=paths.end())return it->second;
    auto raw=read_regular_file(path,512*1024);
    if(!raster_svg(raw,64,64)){error="Missing or invalid SVG: "+QString::fromStdString(path);return {};}
    QByteArray bytes(reinterpret_cast<const char*>(raw.data()),qsizetype(raw.size()));
    auto id=QString::fromLatin1(hash_bytes(bytes));
    if(!assets.contains(id)){
      total+=raw.size();
      if(total>16*1024*1024){error="Embedded artwork exceeds 16 MiB.";return {};}
      assets.insert(id,QString::fromLatin1(bytes.toBase64()));
    }
    paths.emplace(path,id);return id;
  };
  for(size_t i=0;i<specs.size();++i){
    const auto& spec=specs[i];if(spec.empty())continue;
    auto idle=embed(spec.idle),pressed=embed(spec.pressed);
    if(!error.isEmpty())return {};
    art.append(QJsonObject{{"input",QString::fromStdString(bindings[i].name)},{"idle",idle},{"pressed",pressed},
      {"replace",spec.replace},{"tint",spec.tint},{"label",spec.label}});
  }
  auto out=QJsonDocument(QJsonObject{{"format","JKPS Skin"},{"version",1},{"settings",visual},{"artwork",art},{"assets",assets}}).toJson();
  if(size_t(out.size())>max_skin_bytes){error="Skin file is too large.";return {};}
  return out;
}
bool import_skin(const QByteArray& bytes,const QString& asset_directory,obs_data_t* target,QString& error){
  error.clear();
  if(bytes.isEmpty()||size_t(bytes.size())>max_skin_bytes)return fail(error,"Skin is empty or too large.");
  QJsonParseError parse_error;
  auto doc=QJsonDocument::fromJson(bytes,&parse_error);
  auto root=doc.object();
  if(parse_error.error!=QJsonParseError::NoError || root.value("format")!="JKPS Skin" || root.value("version")!=1 ||
     !root.value("settings").isObject()||!root.value("artwork").isArray()||!root.value("assets").isObject())
    return fail(error,"Invalid or unsupported JKPS skin format.");
  auto visual=root.value("settings").toObject();
  for(auto it=visual.begin();it!=visual.end();++it){
    auto key=it.key();auto value=it.value();
    if(known(key,strings)){
      if(!value.isString()||value.toString().size()>4096)return fail(error,"Invalid text setting: "+key);
    }else if(known(key,booleans)){
      if(!value.isBool())return fail(error,"Invalid boolean setting: "+key);
    }else if(known(key,integers)){
      if(!value.isDouble()||std::floor(value.toDouble())!=value.toDouble()||value.toDouble()<0||value.toDouble()>4294967295.)
        return fail(error,"Invalid numeric setting: "+key);
    }else return fail(error,"Unsupported setting: "+key);
  }
  if(!visual.value("keys").isString())return fail(error,"Skin has no input bindings.");
  auto bindings=parse_bindings(visual.value("keys").toString().toStdString());
  if(bindings.empty()&&!trim(visual.value("keys").toString().toStdString()).empty())return fail(error,"Skin has no valid input bindings.");
  auto positions=visual.value("positions").toString().toStdString();
  if(make_layout(bindings.size(),std::clamp(visual.value("columns").toInt(4),1,16),positions).invalid)
    return fail(error,"Skin has invalid key positions.");
  auto assets=root.value("assets").toObject();auto art=root.value("artwork").toArray();
  if(assets.size()>64||art.size()>32)return fail(error,"Too many artwork entries.");
  std::map<QString,QByteArray> decoded;size_t total=0;
  for(auto it=assets.begin();it!=assets.end();++it){
    auto encoded=it.value().toString().toLatin1();
    if(!it.value().isString() || encoded.size()>700000)return fail(error,"Invalid artwork encoding.");
    auto result=QByteArray::fromBase64Encoding(encoded,QByteArray::AbortOnBase64DecodingErrors);
    if(!result || result.decoded.isEmpty()||result.decoded.size()>512*1024 || QString::fromLatin1(hash_bytes(result.decoded))!=it.key())
      return fail(error,"Artwork hash or size is invalid.");
    total+=size_t(result.decoded.size());if(total>16*1024*1024)return fail(error,"Embedded artwork exceeds 16 MiB.");
    std::vector<unsigned char> raw(result.decoded.begin(),result.decoded.end());
    if(!raster_svg(raw,64,64))return fail(error,"Invalid embedded SVG.");
    decoded.emplace(it.key(),std::move(result.decoded));
  }
  std::vector<SvgSpec> specs(bindings.size());std::set<size_t> seen;
  QDir dir(asset_directory);
  if(asset_directory.isEmpty()||!dir.isAbsolute())return fail(error,"Invalid asset cache directory.");
  std::set<QString> used;
  for(const auto& item:art){
    auto entry=item.toObject();
    if(!item.isObject()||!entry.value("input").isString()||!entry.value("idle").isString()||!entry.value("pressed").isString()||
       !entry.value("replace").isBool()||!entry.value("tint").isBool()||!entry.value("label").isBool())return fail(error,"Invalid key artwork entry.");
    auto name=lower(entry.value("input").toString().toStdString());
    auto it=std::find_if(bindings.begin(),bindings.end(),[&](auto& b){return lower(b.name)==name;});
    if(it==bindings.end())return fail(error,"Artwork refers to an unknown input.");
    auto i=size_t(it-bindings.begin());
    if(!seen.insert(i).second)return fail(error,"Duplicate input artwork.");
    auto path=[&](const QString& id)->std::optional<std::string>{
      if(id.isEmpty())return std::string{};
      if(!decoded.contains(id))return {};
      used.insert(id);return dir.filePath(id+".svg").toStdString();
    };
    auto idle=path(entry.value("idle").toString()),pressed=path(entry.value("pressed").toString());
    if(!idle||!pressed)return fail(error,"Missing embedded SVG.");
    specs[i]={*idle,*pressed,entry.value("replace").toBool(),entry.value("tint").toBool(),entry.value("label").toBool()};
  }
  if(!used.empty()&&!dir.mkpath("."))return fail(error,"Could not create asset cache.");
  for(const auto& id:used)if(!save_bytes(dir.filePath(id+".svg"),decoded.at(id)))return fail(error,"Could not save embedded artwork.");
  // Validate and stage assets before changing any source settings.
  auto json=QJsonDocument(visual).toJson(QJsonDocument::Compact);
  std::unique_ptr<obs_data_t,decltype(&obs_data_release)> patch(obs_data_create_from_json(json.constData()),obs_data_release);
  if(!patch)return fail(error,"Could not decode settings.");
  write_svg_settings(patch.get(),bindings,specs);
  obs_data_apply(target,patch.get());return true;
}
bool skin_dialog(obs_source_t* source,bool importing,const char* asset_directory){
  auto* app=qobject_cast<QApplication*>(QCoreApplication::instance());
  if(!source||!app||QThread::currentThread()!=app->thread())return false;
  std::unique_ptr<obs_source_t,decltype(&obs_source_release)> hold(obs_source_get_ref(source),obs_source_release);
  if(!hold)return false;
  auto* parent=QApplication::activeWindow();
  std::unique_ptr<obs_data_t,decltype(&obs_data_release)> settings(obs_source_get_settings(hold.get()),obs_data_release);
  if(!settings || obs_source_removed(hold.get()))return false;
  const auto path=QString::fromUtf8(obs_data_get_string(settings.get(),importing?"skin_import_path":"skin_export_path"));
  if(path.isEmpty())return false;
  if(!importing && QFileInfo::exists(path) &&
     QMessageBox::question(parent,"Export JKPS skin","Replace the existing skin file?")!=QMessageBox::Yes)return false;
  QString error;
  if(importing){
    auto raw=read_regular_file(path.toStdString(),max_skin_bytes);
    QByteArray bytes(reinterpret_cast<const char*>(raw.data()),qsizetype(raw.size()));
    if(import_skin(bytes,QString::fromUtf8(asset_directory?asset_directory:""),settings.get(),error)){
      obs_source_update(hold.get(),nullptr);return true;
    }
  }else{
    auto bytes=export_skin(settings.get(),error);
    if(!bytes.isEmpty()){
      if(save_bytes(path,bytes))return false;
      error="Could not write skin file.";
    }
  }
  blog(LOG_WARNING,"[jkps-overlay] Skin operation failed: %s",error.toUtf8().constData());
  QMessageBox::warning(parent,"JKPS skin",error.isEmpty()?"Could not read skin file.":error);return false;
}
}
