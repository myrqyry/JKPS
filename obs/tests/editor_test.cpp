#include <QApplication>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QDir>
#include <QDialog>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QTest>
#include <obs.h>
#include <obs-nix-platform.h>
#include <iostream>
#include <stdexcept>
#include <cmath>
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
QPoint grid_point(QWidget* canvas,int x,int y){
  double c=std::min((canvas->width()-16.)/16.,(canvas->height()-16.)/8.);
  return QPoint(qRound((canvas->width()-16*c)/2+(x+.5)*c),qRound((canvas->height()-8*c)/2+(y+.5)*c));
}
int main(int argc,char** argv){
  try{
    check(argc==3,"module and data paths");
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    QTemporaryDir temp;check(temp.isValid(),"isolated test config and skin export directory");
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
    check(obs_startup("en-US",temp.path().toUtf8().constData(),nullptr),"obs startup");
    obs_video_info v{};
    v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=640;v.base_height=480;v.output_width=640;v.output_height=480;
    v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_SRGB;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    check(obs_reset_video(&v)==OBS_VIDEO_SUCCESS,"OBS OpenGL initialization");
    obs_module_t* module=nullptr;
    check(obs_open_module(&module,argv[1],argv[2])==MODULE_SUCCESS && obs_init_module(module),"module registration");
    auto* d=obs_data_create();obs_data_set_string(d,"keys","z:Z,x:X");obs_data_set_bool(d,"stats",false);
    auto* source=obs_source_create("jkps.key-overlay","Editor smoke test",d,nullptr);obs_data_release(d);
    check(source!=nullptr,"source creation");
    obs_source_inc_showing(source);
    auto* props=obs_source_properties(source);auto* button=obs_properties_get(props,"visual_layout");
    check(button!=nullptr,"native properties editor action");
    bool operated=false;
    QTimer::singleShot(100,[&]{
      auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if(!dialog || dialog->objectName()!="jkpsLayoutEditor"){if(dialog)dialog->reject();return;}
      auto* canvas=dialog->findChild<QWidget*>("jkpsLayoutCanvas");
      auto* width=dialog->findChild<QSpinBox*>("jkpsKeySpan");
      auto* label=dialog->findChild<QLineEdit*>("jkpsKeyLabel");
      if(!canvas || !width || !label){dialog->reject();return;}
      // Real Qt mouse events: move the first key down one row.
      auto start=grid_point(canvas,0,0),dest=grid_point(canvas,0,1);
      QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,start);
      QTest::mouseMove(canvas,dest);
      QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,dest);
      width->setValue(2);
      QTest::mouseClick(label,Qt::LeftButton);
      label->selectAll();label->insert("K1");
      // Try colliding with the other key; must leave the last valid position intact.
      start=grid_point(canvas,0,1);dest=grid_point(canvas,0,0);
      QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,start);
      QTest::mouseMove(canvas,dest);
      QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,dest);
      auto* artwork=dialog->findChild<QPushButton*>("jkpsKeyArtwork");
      if(!artwork){dialog->reject();return;}
      bool assigned=false;
      QTimer::singleShot(60,[&]{
        auto* art=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if(!art || art->objectName()!="jkpsSvgEditor"){if(art)art->reject();return;}
        auto* idle=art->findChild<QLineEdit*>("jkpsSvgIdle");
        auto* pressed=art->findChild<QLineEdit*>("jkpsSvgPressed");
        auto* mode=art->findChild<QComboBox*>("jkpsSvgMode");
        auto* tint=art->findChild<QCheckBox*>("jkpsSvgTint");
        if(idle && pressed && mode && tint){
          idle->setText(QString::fromUtf8(JKPS_TEST_ASSETS "/idle.svg"));
          pressed->setText(QString::fromUtf8(JKPS_TEST_ASSETS "/pressed.svg"));
          mode->setCurrentIndex(1);tint->setChecked(false);assigned=true;art->accept();
        }else art->reject();
      });
      QTest::mouseClick(artwork,Qt::LeftButton);
      operated=assigned;dialog->accept();
    });
    check(obs_property_button_clicked(button,source) && operated,"editor accepts and refreshes OBS properties");
    d=obs_source_get_settings(source);
    check(std::string(obs_data_get_string(d,"positions"))=="0:1:2,1:0","drag, resize and reject collision serialized");
    check(std::string(obs_data_get_string(d,"keys"))=="z:K1,x:X","label saved");
    auto* art_array=obs_data_get_array(d,"svg_art");
    check(art_array && obs_data_array_count(art_array)==1,"one per-input SVG assignment saved");
    auto* art=obs_data_array_item(art_array,0);
    check(std::string(obs_data_get_string(art,"input"))=="z" &&
          std::string(obs_data_get_string(art,"idle"))==JKPS_TEST_ASSETS "/idle.svg" &&
          std::string(obs_data_get_string(art,"pressed"))==JKPS_TEST_ASSETS "/pressed.svg" &&
          obs_data_get_bool(art,"replace") && !obs_data_get_bool(art,"tint"),"SVG paths and modes persist by input name");
    obs_data_release(art);obs_data_array_release(art_array);
    obs_data_release(d);
    QTest::qWait(150);
    check(obs_source_get_width(source)==192 && obs_source_get_height(source)==442,"edited source geometry updated");
    operated=false;
    QTimer::singleShot(100,[&]{
      auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if(!dialog)return;
      auto* reset=dialog->findChild<QPushButton*>("jkpsAutomaticLayout");
      if(reset){QTest::mouseClick(reset,Qt::LeftButton);operated=true;}
      dialog->reject();
    });
    check(!obs_property_button_clicked(button,source) && operated,"cancel editor");
    d=obs_source_get_settings(source);
    check(std::string(obs_data_get_string(d,"positions"))=="0:1:2,1:0","cancel preserves source settings");
    obs_data_release(d);
    QTimer::singleShot(100,[&]{
      if(auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()))dialog->accept();
    });
    check(!obs_property_button_clicked(button,source),"no-op accept does not rewrite source");
    const auto skin=temp.filePath("export.jkps-skin");
    auto* export_button=obs_properties_get(props,"export_skin");
    auto* import_button=obs_properties_get(props,"import_skin");
    check(export_button && import_button && obs_properties_get(props,"skin_import_path") && obs_properties_get(props,"skin_export_path"),"native skin actions and paths");
    d=obs_data_create();obs_data_set_string(d,"skin_export_path",skin.toUtf8().constData());
    obs_data_set_string(d,"skin_import_path",skin.toUtf8().constData());obs_source_update(source,d);obs_data_release(d);
    QTest::qWait(100);
    obs_property_button_clicked(export_button,source);
    check(QFileInfo(skin).size()>0,"actual properties export writes skin");
    d=obs_data_create();obs_data_set_string(d,"positions","");obs_data_set_string(d,"keys","a:A");
    obs_source_update(source,d);obs_data_release(d);QTest::qWait(100);
    check(obs_property_button_clicked(import_button,source),"actual properties import refreshes source");
    d=obs_source_get_settings(source);
    check(std::string(obs_data_get_string(d,"keys"))=="z:K1,x:X" &&
          std::string(obs_data_get_string(d,"positions"))=="0:1:2,1:0","skin restores layout and labels");
    art_array=obs_data_get_array(d,"svg_art");art=obs_data_array_item(art_array,0);
    check(QFileInfo(QString::fromUtf8(obs_data_get_string(art,"idle"))).isFile() &&
          QString::fromUtf8(obs_data_get_string(art,"idle")).startsWith(temp.path()),"skin extracts assets into isolated module config");
    obs_data_release(art);obs_data_array_release(art_array);obs_data_release(d);
    obs_properties_destroy(props);obs_source_dec_showing(source);obs_source_release(source);obs_shutdown();
    std::cout<<"Native Qt properties callback, drag, resize, label, collision, SVG assignment, skin import/export and cancel PASS\n";
    return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
