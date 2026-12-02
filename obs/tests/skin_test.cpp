#include "skin_pack.hpp"
#include "svg_settings.hpp"
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  QTemporaryDir dir;check(dir.isValid(),"temp directory");
  auto input=obs_data_create(),output=obs_data_create();
  obs_data_set_string(input,"keys","z:Z,x:X");obs_data_set_string(input,"positions","0:0,1:0");
  obs_data_set_int(input,"key_width",100);obs_data_set_bool(input,"rhythm_holds",true);obs_data_set_string(input,"animation","punch");obs_data_set_string(input,"trail_fx","ghost");obs_data_set_string(input,"companion_deck","drums");obs_data_set_int(input,"trail_density",7);obs_data_set_int(input,"animation_strength",65);obs_data_set_int(input,"trail_strength",85);
  obs_data_set_string(input,"tablet_path","/dev/input/private");obs_data_set_int(input,"tosu_port",9999);
  const auto asset=dir.filePath("original.svg");QFile file(asset);check(file.open(QIODevice::WriteOnly),"fixture SVG");
  file.write("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'><circle cx='5' cy='5' r='5' fill='red'/></svg>");file.close();
  std::vector<SvgSpec> specs(2);specs[0].idle=asset.toStdString();specs[0].pressed=asset.toStdString();specs[0].replace=true;
  write_svg_settings(input,parse_bindings("z:Z,x:X"),specs);
  QString error;auto pack=export_skin(input,error);check(!pack.isEmpty(),"create skin pack");
  check(!pack.contains(asset.toUtf8())&&!pack.contains("/dev/input/private")&&!pack.contains("tosu_port"),"portable no local hardware or artwork path");
  QFile::remove(asset);
  auto cache=dir.filePath("cache");obs_data_set_int(output,"tosu_port",24050);
  check(import_skin(pack,cache,output,error),"import after original artwork removed");
  check(obs_data_get_bool(output,"rhythm_holds") && obs_data_get_int(output,"key_width")==100 && std::string(obs_data_get_string(output,"animation"))=="punch" && std::string(obs_data_get_string(output,"trail_fx"))=="ghost" && std::string(obs_data_get_string(output,"companion_deck"))=="drums" && obs_data_get_int(output,"trail_density")==7 && obs_data_get_int(output,"animation_strength")==65 && obs_data_get_int(output,"trail_strength")==85 && obs_data_get_int(output,"tosu_port")==24050,"appearance round trip and hardware unaffected");
  auto art=read_svg_settings(output,parse_bindings("z:Z,x:X"));
  check(art[0].idle==art[0].pressed && art[0].replace && load_svg(art[0].idle,100,100),"embedded SVG restored and deduplicated");
  auto broken=QJsonDocument::fromJson(pack).object();broken["version"]=99;
  check(!import_skin(QJsonDocument(broken).toJson(),cache,output,error),"reject unsupported schema");
  broken=QJsonDocument::fromJson(pack).object();auto settings=broken["settings"].toObject();settings["key_width"]="wrong";broken["settings"]=settings;
  check(!import_skin(QJsonDocument(broken).toJson(),cache,output,error)&&obs_data_get_int(output,"key_width")==100,"reject malformed settings atomically");
  obs_data_release(input);obs_data_release(output);
  std::cout<<"portable skin roundtrip, embedded artwork, scope and validation PASS\n";
}
