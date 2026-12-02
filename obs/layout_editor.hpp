#pragma once
#include "layout.hpp"
#include "svg_art.hpp"
#include <QDialog>
#include <QWidget>
#include <functional>

class QComboBox;
class QSpinBox;
class QLineEdit;
class QPushButton;
class QLabel;
struct obs_source;

namespace jkps {
struct LayoutDraft {
  std::vector<Binding> bindings;
  std::vector<Slot> slots;
  std::vector<std::optional<uint32_t>> colors;
  std::vector<SvgSpec> artwork;
  int columns=4;
  uint32_t accent=0xffc98b8b;
  bool automatic=false;
};
class LayoutCanvas : public QWidget {
  LayoutDraft& draft;
  int selected=-1;
  bool dragging=false;
  QPointF grab;
  std::optional<Slot> ghost;
  double cell()const;
  QPointF origin()const;
  QRectF key_rect(Slot slot)const;
public:
  explicit LayoutCanvas(LayoutDraft& d,QWidget* parent=nullptr);
  std::function<void(int)> selection_changed;
  std::function<void()> layout_changed;
  std::function<void(bool)> drop_finished;
  void select(int index);
protected:
  void paintEvent(QPaintEvent*)override;
  void mousePressEvent(QMouseEvent*)override;
  void mouseMoveEvent(QMouseEvent*)override;
  void mouseReleaseEvent(QMouseEvent*)override;
  void keyPressEvent(QKeyEvent*)override;
};
class LayoutEditor : public QDialog {
  LayoutDraft draft;
  LayoutCanvas* canvas;
  QComboBox* selector;
  QSpinBox* span;
  QLineEdit* label;
  QPushButton* color;
  QPushButton* artwork;
  QLabel* status;
  int selected=0;
  void refresh();
  void choose(int);
public:
  explicit LayoutEditor(LayoutDraft d,QWidget* parent=nullptr);
  const LayoutDraft& result()const{return draft;}
};
bool edit_source_layout(obs_source* source);
}
