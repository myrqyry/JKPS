#include "layout_editor.hpp"
#include "svg_settings.hpp"
#include <QApplication>
#include <QColorDialog>
#include <QCheckBox>
#include <QFileDialog>
#include <QImage>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QScreen>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>
#include <obs.h>
#include <memory>
#include <cstdio>
#include <cmath>
namespace jkps {
static QColor color_of(uint32_t c){return QColor(c&255,(c>>8)&255,(c>>16)&255,c>>24);}
static uint32_t color_value(QColor c){return uint32_t(c.red())|(uint32_t(c.green())<<8)|(uint32_t(c.blue())<<16)|(uint32_t(c.alpha())<<24);}
static bool edit_artwork(SvgSpec& spec,uint32_t accent,QWidget* parent){
  QDialog dialog(parent);dialog.setWindowTitle("SVG key artwork");dialog.setObjectName("jkpsSvgEditor");
  auto* root=new QVBoxLayout(&dialog);
  auto* description=new QLabel("Choose local SVGs for the idle and pressed states. Empty pressed artwork reuses idle. Missing or invalid artwork falls back to the normal keycap.");
  description->setWordWrap(true);root->addWidget(description);
  auto* form=new QFormLayout;root->addLayout(form);
  auto field=[&](const char* title,const char* object,const std::string& initial){
    auto* row=new QHBoxLayout;
    auto* path=new QLineEdit(QString::fromStdString(initial));path->setObjectName(object);
    path->setPlaceholderText("No SVG selected");path->setClearButtonEnabled(true);
    auto* browse=new QPushButton("Browse…");
    QObject::connect(browse,&QPushButton::clicked,&dialog,[&,path]{
      auto picked=QFileDialog::getOpenFileName(&dialog,"Select SVG artwork",path->text(),"SVG files (*.svg);;All files (*)");
      if(!picked.isEmpty())path->setText(picked);
    });
    row->addWidget(path,1);row->addWidget(browse);form->addRow(title,row);return path;
  };
  auto* idle=field("Idle SVG","jkpsSvgIdle",spec.idle);
  auto* pressed=field("Pressed SVG","jkpsSvgPressed",spec.pressed);
  auto* mode=new QComboBox;mode->setObjectName("jkpsSvgMode");
  mode->addItem("Icon inside keycap");mode->addItem("Replace entire keycap");mode->setCurrentIndex(spec.replace?1:0);
  form->addRow("Artwork mode",mode);
  auto* tint=new QCheckBox("Tint with idle text / pressed accent (icon contrast adjusted)");tint->setObjectName("jkpsSvgTint");tint->setChecked(spec.tint);form->addRow(tint);
  auto* label=new QCheckBox("Show text label over / below artwork");label->setObjectName("jkpsSvgLabel");label->setChecked(spec.label);form->addRow(label);
  auto* previews=new QHBoxLayout;
  auto preview=[&](const char* caption){
    auto* col=new QVBoxLayout;auto* title=new QLabel(caption);title->setAlignment(Qt::AlignCenter);col->addWidget(title);
    auto* view=new QLabel;view->setFixedSize(144,90);view->setAlignment(Qt::AlignCenter);
    view->setFrameShape(QFrame::StyledPanel);col->addWidget(view,0,Qt::AlignHCenter);previews->addLayout(col);return view;
  };
  auto* idle_view=preview("Idle");auto* press_view=preview("Pressed");root->addLayout(previews);
  auto redraw=[&]{
    auto i=load_svg(idle->text().toStdString(),136,82);
    auto p=pressed->text().isEmpty()?i:load_svg(pressed->text().toStdString(),136,82);
    if(!p)p=i;
    auto show=[&](QLabel* view,const SvgImage& image,uint32_t color){
      if(!image){view->setPixmap(QPixmap{});view->setText("Default keycap");return;}
      auto* surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,136,82);
      auto* c=cairo_create(surface);
      draw_svg(c,image,0,0,136,82,tint->isChecked()?std::optional<uint32_t>(color):std::nullopt);
      cairo_destroy(c);cairo_surface_flush(surface);
      QImage bitmap(cairo_image_surface_get_data(surface),136,82,cairo_image_surface_get_stride(surface),QImage::Format_ARGB32_Premultiplied);
      view->setPixmap(QPixmap::fromImage(bitmap.copy()));cairo_surface_destroy(surface);
    };
    show(idle_view,i,color_value(parent->palette().color(QPalette::Text)));
    show(press_view,p,accent);
  };
  QObject::connect(idle,&QLineEdit::editingFinished,&dialog,redraw);
  QObject::connect(pressed,&QLineEdit::editingFinished,&dialog,redraw);
  QObject::connect(tint,&QCheckBox::toggled,&dialog,[&](bool){redraw();});
  auto* refresh=new QPushButton("Refresh preview");root->addWidget(refresh,0,Qt::AlignHCenter);
  QObject::connect(refresh,&QPushButton::clicked,&dialog,redraw);
  auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);root->addWidget(buttons);
  QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
  QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
  redraw();dialog.resize(540,350);
  if(dialog.exec()!=QDialog::Accepted)return false;
  spec.idle=idle->text().toStdString();spec.pressed=pressed->text().toStdString();
  spec.replace=mode->currentIndex()==1;spec.tint=tint->isChecked();spec.label=label->isChecked();
  return true;
}
LayoutCanvas::LayoutCanvas(LayoutDraft& d,QWidget* parent):QWidget(parent),draft(d){
  setObjectName("jkpsLayoutCanvas");
  setMinimumSize(320,180);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
  setFocusPolicy(Qt::StrongFocus);
  setAccessibleName("Input layout grid; drag keys or use arrow keys to move selected key");
}
double LayoutCanvas::cell()const{return std::max(1.,std::min((width()-16.)/16.,(height()-16.)/8.));}
QPointF LayoutCanvas::origin()const{return {(width()-cell()*16)/2,(height()-cell()*8)/2};}
QRectF LayoutCanvas::key_rect(Slot s)const{
  auto p=origin()+QPointF(s.x*cell(),s.y*cell());
  return QRectF(p,QSizeF(s.span*cell(),cell())).adjusted(2,2,-2,-2);
}
void LayoutCanvas::select(int i){selected=i;update();}
void LayoutCanvas::paintEvent(QPaintEvent*){
  QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
  auto pal=palette();p.fillRect(rect(),pal.color(QPalette::Base));
  const auto o=origin();const auto c=cell();
  auto grid=pal.color(QPalette::Text);grid.setAlpha(25);
  p.setPen(grid);
  for(int i=0;i<=16;++i)p.drawLine(QPointF(o.x()+i*c,o.y()),QPointF(o.x()+i*c,o.y()+8*c));
  for(int i=0;i<=8;++i)p.drawLine(QPointF(o.x(),o.y()+i*c),QPointF(o.x()+16*c,o.y()+i*c));
  for(size_t i=0;i<draft.slots.size();++i){
    auto r=key_rect(draft.slots[i]);
    auto accent=color_of(draft.colors[i].value_or(draft.accent));accent.setAlpha(255);
    auto base=pal.color(QPalette::Button);
    p.setBrush(base);p.setPen(QPen(int(i)==selected?pal.color(QPalette::Highlight):accent,int(i)==selected?2:1));
    p.drawRoundedRect(r,5,5);
    p.setPen(pal.color(QPalette::ButtonText));
    auto label=QString::fromStdString(draft.bindings[i].label);
    p.drawText(r.adjusted(3,1,-3,-1),Qt::AlignCenter,p.fontMetrics().elidedText(label,Qt::ElideRight,int(r.width())-6));
  }
  if(ghost && selected>=0){
    bool valid=can_place(draft.slots,size_t(selected),*ghost);
    QColor c=valid?pal.color(QPalette::Highlight):QColor(210,70,70);
    c.setAlpha(100);p.setBrush(c);p.setPen(QPen(c,2));p.drawRoundedRect(key_rect(*ghost),5,5);
  }
}
void LayoutCanvas::mousePressEvent(QMouseEvent* e){
  if(e->button()!=Qt::LeftButton)return;
  for(size_t i=0;i<draft.slots.size();++i)if(key_rect(draft.slots[i]).contains(e->position())){
    select(int(i));if(selection_changed)selection_changed(selected);
    const auto s=draft.slots[i];grab=e->position()-origin()-QPointF(s.x*cell(),s.y*cell());
    dragging=true;ghost=s;setFocus();update();return;
  }
}
void LayoutCanvas::mouseMoveEvent(QMouseEvent* e){
  if(!dragging || selected<0)return;
  auto pos=(e->position()-origin()-grab)/cell();
  auto s=draft.slots[size_t(selected)];
  s.x=qRound(pos.x());s.y=qRound(pos.y());ghost=s;update();
}
void LayoutCanvas::mouseReleaseEvent(QMouseEvent* e){
  if(e->button()!=Qt::LeftButton || !dragging)return;
  mouseMoveEvent(e);dragging=false;
  bool moved=ghost && selected>=0 &&
    (ghost->x!=draft.slots[size_t(selected)].x || ghost->y!=draft.slots[size_t(selected)].y);
  bool ok=ghost && selected>=0 && move_slot(draft.slots,size_t(selected),*ghost);
  ghost.reset();
  if(ok && moved){draft.automatic=false;if(layout_changed)layout_changed();}
  if(drop_finished)drop_finished(ok);
  update();
}
void LayoutCanvas::keyPressEvent(QKeyEvent* e){
  if(selected<0 || size_t(selected)>=draft.slots.size()){QWidget::keyPressEvent(e);return;}
  auto s=draft.slots[size_t(selected)];
  switch(e->key()){
    case Qt::Key_Left:--s.x;break;case Qt::Key_Right:++s.x;break;
    case Qt::Key_Up:--s.y;break;case Qt::Key_Down:++s.y;break;
    default:QWidget::keyPressEvent(e);return;
  }
  bool ok=move_slot(draft.slots,size_t(selected),s);
  if(ok){draft.automatic=false;if(layout_changed)layout_changed();}
  if(drop_finished)drop_finished(ok);
  update();
}
LayoutEditor::LayoutEditor(LayoutDraft d,QWidget* parent):QDialog(parent),draft(std::move(d)){
  draft.colors.resize(draft.bindings.size());
  draft.artwork.resize(draft.bindings.size());
  setWindowTitle("JKPS • Visual layout editor");setObjectName("jkpsLayoutEditor");
  setWindowModality(Qt::ApplicationModal);resize(800,500);
  auto* root=new QVBoxLayout(this);
  auto* intro=new QLabel("Drag inputs on the grid. Select a key to change its label, width, accent or SVG artwork.");
  intro->setWordWrap(true);root->addWidget(intro);
  canvas=new LayoutCanvas(draft,this);root->addWidget(canvas,1);
  auto* controls=new QHBoxLayout;
  selector=new QComboBox;selector->setObjectName("jkpsSelectedInput");
  for(auto& b:draft.bindings)selector->addItem(QString::fromStdString(b.name));
  controls->addWidget(selector,1);
  span=new QSpinBox;span->setObjectName("jkpsKeySpan");span->setRange(1,16);span->setPrefix("Width ");controls->addWidget(span);
  label=new QLineEdit;label->setObjectName("jkpsKeyLabel");label->setPlaceholderText("Display label");
  label->setValidator(new QRegularExpressionValidator(QRegularExpression("[^,\\r\\n]*"),label));
  controls->addWidget(label,2);
  color=new QPushButton("Accent…");color->setObjectName("jkpsKeyAccent");controls->addWidget(color);
  auto* clear=new QPushButton("Inherit");controls->addWidget(clear);root->addLayout(controls);
  artwork=new QPushButton("SVG artwork…");artwork->setObjectName("jkpsKeyArtwork");
  root->addWidget(artwork,0,Qt::AlignLeft);
  connect(artwork,&QPushButton::clicked,this,[this]{
    if(selected<0)return;
    auto i=size_t(selected);
    if(edit_artwork(draft.artwork[i],draft.colors[i].value_or(draft.accent),this))refresh();
  });
  auto* lower=new QHBoxLayout;
  auto* automatic=new QPushButton("Automatic layout");automatic->setObjectName("jkpsAutomaticLayout");lower->addWidget(automatic);
  status=new QLabel;status->setWordWrap(true);lower->addWidget(status,1);root->addLayout(lower);
  auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);root->addWidget(buttons);
  connect(buttons,&QDialogButtonBox::accepted,this,&QDialog::accept);
  connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
  canvas->selection_changed=[this](int i){choose(i);};
  canvas->layout_changed=[this]{refresh();};
  canvas->drop_finished=[this](bool ok){status->setText(ok?"":"That position overlaps another key or is outside the grid.");};
  connect(selector,&QComboBox::currentIndexChanged,this,[this](int i){choose(i);});
  connect(span,&QSpinBox::valueChanged,this,[this](int value){
    if(selected<0)return;
    auto s=draft.slots[size_t(selected)];s.span=value;
    if(move_slot(draft.slots,size_t(selected),s)){draft.automatic=false;status->clear();}
    else status->setText("Not enough space to widen this key.");
    refresh();
  });
  connect(label,&QLineEdit::textEdited,this,[this](const QString& value){
    if(selected<0)return;
    auto& b=draft.bindings[size_t(selected)];b.label=value.trimmed().isEmpty()?b.name:value.toStdString();
    canvas->update();
  });
  connect(color,&QPushButton::clicked,this,[this]{
    if(selected<0)return;
    auto c=QColorDialog::getColor(color_of(draft.colors[size_t(selected)].value_or(draft.accent)),this,"Key accent",QColorDialog::ShowAlphaChannel);
    if(c.isValid()){draft.colors[size_t(selected)]=color_value(c);refresh();}
  });
  connect(clear,&QPushButton::clicked,this,[this]{if(selected>=0){draft.colors[size_t(selected)].reset();refresh();}});
  connect(automatic,&QPushButton::clicked,this,[this]{
    draft.slots=make_layout(draft.bindings.size(),draft.columns,"").slots;draft.automatic=true;status->clear();refresh();
  });
  choose(draft.bindings.empty()?-1:0);
}
void LayoutEditor::choose(int i){selected=i;canvas->select(i);refresh();}
void LayoutEditor::refresh(){
  QSignalBlocker b1(selector),b2(span),b3(label);
  selector->setCurrentIndex(selected);
  bool valid=selected>=0 && size_t(selected)<draft.slots.size();
  span->setEnabled(valid);label->setEnabled(valid);color->setEnabled(valid);artwork->setEnabled(valid);
  if(valid){
    span->setValue(draft.slots[size_t(selected)].span);
    label->setText(QString::fromStdString(draft.bindings[size_t(selected)].label));
    artwork->setText(draft.artwork[size_t(selected)].empty()?"SVG artwork…":"SVG artwork… (assigned)");
    auto c=color_of(draft.colors[size_t(selected)].value_or(draft.accent));
    QPixmap swatch(16,16);swatch.fill(c);color->setIcon(QIcon(swatch));
  }
  canvas->update();
}
bool edit_source_layout(obs_source* source){
  auto* app=qobject_cast<QApplication*>(QCoreApplication::instance());
  if(!source || !app || QThread::currentThread()!=app->thread())return false;
  std::unique_ptr<obs_source_t,decltype(&obs_source_release)> hold(obs_source_get_ref(source),obs_source_release);
  if(!hold)return false;
  std::unique_ptr<obs_data_t,decltype(&obs_data_release)> settings(obs_source_get_settings(hold.get()),obs_data_release);
  if(!settings)return false;
  auto* d=settings.get();
  LayoutDraft draft;
  const std::string original_keys=obs_data_get_string(d,"keys"),original_positions=obs_data_get_string(d,"positions"),original_colors=obs_data_get_string(d,"key_colors");
  const auto original_columns=obs_data_get_int(d,"columns");
  draft.bindings=parse_bindings(original_keys);
  draft.columns=static_cast<int>(std::clamp(obs_data_get_int(d,"columns"),1LL,16LL));
  auto layout=make_layout(draft.bindings.size(),draft.columns,original_positions);
  draft.slots=std::move(layout.slots);draft.automatic=!layout.custom;
  draft.colors=parse_colors(original_colors);draft.accent=uint32_t(obs_data_get_int(d,"active"));
  draft.artwork=read_svg_settings(d,draft.bindings);
  draft.colors.resize(draft.bindings.size());
  const auto initial=draft;
  LayoutEditor editor(std::move(draft));
  if(auto* active=QApplication::activeWindow()){
    auto area=active->screen()->availableGeometry();
    editor.resize(std::min(editor.width(),area.width()-20),std::min(editor.height(),area.height()-20));
    editor.move(area.center()-editor.rect().center());
  }
  if(editor.exec()!=QDialog::Accepted)return false;
  if(obs_source_removed(hold.get()))return false;
  // Do not overwrite a concurrent external edit while the modal dialog was open.
  if(original_keys!=obs_data_get_string(d,"keys") || original_positions!=obs_data_get_string(d,"positions") || original_colors!=obs_data_get_string(d,"key_colors") || original_columns!=obs_data_get_int(d,"columns"))return false;
  if(read_svg_settings(d,initial.bindings)!=initial.artwork)return false;
  const auto& result=editor.result();
  bool labels_changed=false;
  for(size_t i=0;i<result.bindings.size();++i)
    if(result.bindings[i].label!=initial.bindings[i].label)labels_changed=true;
  const bool positions_changed=result.automatic!=initial.automatic || serialize_slots(result.slots)!=serialize_slots(initial.slots);
  const bool colors_changed=result.colors!=initial.colors;
  const bool artwork_changed=result.artwork!=initial.artwork;
  if(!labels_changed && !positions_changed && !colors_changed && !artwork_changed)return false;
  std::string keys,colors;
  for(size_t i=0;i<result.bindings.size();++i){
    if(i){keys+=',';colors+=',';}
    auto& b=result.bindings[i];keys+=b.name+":"+b.label;
    if(result.colors[i]){
      auto c=*result.colors[i];char buf[10];std::snprintf(buf,sizeof buf,"#%02x%02x%02x%02x",c&255,(c>>8)&255,(c>>16)&255,c>>24);colors+=buf;
    }
  }
  if(labels_changed)obs_data_set_string(d,"keys",keys.c_str());
  if(positions_changed)obs_data_set_string(d,"positions",result.automatic?"":serialize_slots(result.slots).c_str());
  if(colors_changed)obs_data_set_string(d,"key_colors",colors.c_str());
  if(artwork_changed)write_svg_settings(d,result.bindings,result.artwork);
  obs_source_update(hold.get(),nullptr);
  return true;
}
}
