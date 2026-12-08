#pragma once
#include "StudioLanguage.h"
#include "ConfigEditors.h"
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>

namespace TallyForms {
inline void check(bool ok, const QString& message)
{
    if (!ok) throw std::runtime_error(message.toStdString());
}

inline QString join(const QJsonArray& values)
{
    QStringList result;
    for (const auto& value : values)
        result << (value.isDouble() ? QString::number(value.toDouble(), 'g', 17) : value.toString());
    return result.join(", ");
}

inline QJsonArray numericList(const QString& text)
{
    QJsonArray result;
    for (auto token : text.split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts)) {
        bool ok;
        double v = token.toDouble(&ok);
        check(ok && std::isfinite(v), uiText("请输入有限数值，使用逗号或空格分隔。"));
        result.append(v);
    }
    check(!result.isEmpty(), uiText("请填写数值。"));
    return result;
}

inline void integers(const QJsonArray& values, int minimum)
{
    for (const auto& v : values) {
        auto x = v.toDouble();
        check(x >= minimum && x <= std::numeric_limits<int>::max() && x == std::floor(x),
              QString(uiText("编号须为不小于 %1 的整数。")).arg(minimum));
    }
}

inline void edges(const QJsonArray& values, double minimum, double maximum)
{
    check(values.size() >= 2, uiText("至少需要两个递增边界。"));
    for (int i = 0; i < values.size(); ++i) {
        double x = values.at(i).toDouble();
        check(x >= minimum && x <= maximum && (i == 0 || x > values.at(i-1).toDouble()),
              uiText("请检查分组边界的取值范围和递增顺序。"));
    }
}

inline void buttons(QDialog& dialog, QVBoxLayout* layout, std::function<void()> accept)
{
    auto box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(box);
    QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(box, &QDialogButtonBox::accepted, &dialog, [&dialog, accept] {
        try { accept(); dialog.accept(); }
        catch (const std::exception& e) { QMessageBox::warning(&dialog, uiText("参数错误"), QString::fromUtf8(e.what())); }
    });
}

inline double scalar(QLineEdit* field)
{
    auto v = numericList(field->text());
    check(v.size() == 1, uiText("此字段需要一个数值。"));
    return v[0].toDouble();
}

inline bool editFilter(QWidget* parent, QJsonObject& output)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText("统计过滤器"));
    dialog.resize(520, 320);
    auto layout = new QVBoxLayout(&dialog);
    auto form = new QFormLayout;
    layout->addLayout(form);
    auto type = new QComboBox;
    type->setObjectName("filterType");
    const QList<QPair<QString,QString>> types {
        {uiText("入射能量 (eV)"), "energy"}, {uiText("出射能量 (eV)"), "energyout"}, {uiText("粒子类型"), "particle"},
        {uiText("时间 (s)"), "time"}, {uiText("权重"), "weight"}, {uiText("散射角余弦"), "mu"}, {uiText("表面法向余弦"), "musurface"},
        {uiText("极角 (rad)"), "polar"}, {uiText("方位角 (rad)"), "azimuthal"}, {uiText("碰撞次数"), "collision"},
        {uiText("迟发群编号"), "delayedgroup"}, {uiText("栅元"), "cell"}, {uiText("粒子出生栅元"), "cellborn"},
        {uiText("跨面前栅元"), "cellfrom"}, {uiText("栅元实例"), "cellinstance"}, {uiText("同栅元全部实例"), "distribcell"},
        {uiText("材料"), "material"}, {uiText("跨面前材料"), "materialfrom"}, {"Universe", "universe"}, {uiText("表面"), "surface"},
        {uiText("母核素"), "parentnuclide"}, {uiText("能量响应函数"), "energyfunction"}, {uiText("Legendre 多项式"), "legendre"},
        {uiText("球谐展开"), "sphericalharmonics"}, {uiText("空间 Legendre 多项式"), "spatiallegendre"},
        {uiText("Zernike 圆盘展开"), "zernike"}, {uiText("Zernike 径向展开"), "zernikeradial"},
        {uiText("直角非均匀网格"), "mesh.rectilinear"}, {uiText("柱坐标网格"), "mesh.cylindrical"}, {uiText("球坐标网格"), "mesh.spherical"}
    };
    for (const auto& pair : types) type->addItem(pair.first + " · " + pair.second, pair.second);
    auto original = output.value("type").toString();
    auto mesh = output.value("mesh").toObject();
    if (original == "mesh") original += "." + mesh["type"].toString("regular");
    if (!original.isEmpty() && type->findData(original) < 0) {
        QMessageBox::information(parent, uiText("过滤器"), uiText("该过滤器可在高级 JSON 页编辑。"));
        return false;
    }
    type->setCurrentIndex(qMax(0, type->findData(original)));
    form->addRow(uiText("类型"), type);
    auto field = [&](QString key, QString title) {
        auto edit = new QLineEdit;
        edit->setObjectName(key);
        form->addRow(title, edit);
        return edit;
    };
    auto bins = field("filterBins", uiText("分组或编号"));
    auto axis2 = field("filterAxis2", uiText("第二轴"));
    auto axis3 = field("filterAxis3", uiText("第三轴"));
    auto secondary = field("filterY", uiText("响应系数 Y"));
    auto interpolation = new QComboBox;
    interpolation->addItems({"linear-linear","histogram","linear-log","log-linear","log-log","quadratic","cubic"});
    form->addRow(uiText("插值方式"), interpolation);
    auto particle = new QComboBox;
    particle->addItems({uiText("加入粒子…"),"neutron","photon","electron","positron"});
    form->addRow(uiText("常用粒子"), particle);
    QObject::connect(particle, &QComboBox::activated, &dialog, [=](int index) {
        if (!index) return;
        auto names = parseConfigurationList(bins->text());
        if (!names.contains(particle->itemText(index))) names.append(particle->itemText(index));
        bins->setText(join(names)); particle->setCurrentIndex(0);
    });
    auto order = new QSpinBox;
    order->setRange(0, std::numeric_limits<int>::max());
    form->addRow(uiText("展开阶数"), order);
    auto axis = new QComboBox;
    axis->addItems({"x","y","z"});
    form->addRow(uiText("展开轴"), axis);
    auto cosine = new QComboBox;
    cosine->addItems({"particle","scatter"});
    form->addRow(uiText("角度变量"), cosine);
    auto params = field("filterParams", uiText("参数 (cm)"));
    auto hint = new QLabel;
    hint->setWordWrap(true);
    form->addRow(hint);
    auto update = [=, &output] {
        auto k = type->currentData().toString();
        bool same = k == original;
        bool spatial = k == "spatiallegendre", zernike = k.startsWith("zernike");
        bool poly = spatial || zernike || k == "legendre" || k == "sphericalharmonics";
        bool grid = k.startsWith("mesh."), cyl = k == "mesh.cylindrical", sph = k == "mesh.spherical";
        bool fn = k == "energyfunction";
        form->setRowVisible(bins, !poly);
        form->setRowVisible(axis2, grid);
        form->setRowVisible(axis3, grid);
        form->setRowVisible(secondary, fn);
        form->setRowVisible(interpolation, fn);
        form->setRowVisible(particle, k == "particle");
        form->setRowVisible(order, poly);
        form->setRowVisible(axis, spatial);
        form->setRowVisible(cosine, k == "sphericalharmonics");
        form->setRowVisible(params, spatial || zernike || cyl || sph);
        auto label = [&](QWidget* w, QString title){ qobject_cast<QLabel*>(form->labelForField(w))->setText(title); };
        label(bins, grid ? (cyl || sph ? uiText("r 边界 (cm)") : uiText("x 边界 (cm)")) : fn ? uiText("能量点 (eV)") : uiText("分组或编号"));
        label(axis2, sph ? uiText("θ 边界 (rad)") : cyl ? uiText("φ 边界 (rad)") : uiText("y 边界 (cm)"));
        label(axis3, sph ? uiText("φ 边界 (rad)") : uiText("z 边界 (cm)"));
        label(params, spatial ? uiText("最小、最大 (cm)") : zernike ? uiText("圆心 x、y 和半径 (cm)") : uiText("网格原点 x、y、z (cm)"));
        QString help = uiText("多个值可用逗号或空格分隔。");
        QString initial = "1";
        if (k.startsWith("energy")) initial = "0, 1e5, 1e6, 2e7";
        if (k == "time") initial = "0, 1e-6, 1e-5";
        if (k == "weight") initial = "0, 1, 2";
        if (k == "mu" || k == "musurface") initial = "-1, 0, 1";
        if (k == "polar") initial = "0, 1.57079632679, 3.141592653589793";
        if (k == "azimuthal") initial = "-3.141592653589793, 0, 3.141592653589793";
        if (k == "mu" || k == "musurface" || k == "polar" || k == "azimuthal")
            help = uiText("填写递增边界，或填写一个正整数以等分完整角域。");
        if (k == "particle") initial = "neutron";
        if (k == "parentnuclide") initial = "U235";
        if (k == "cellinstance") { initial = "1:0"; help = uiText("每项填写 栅元编号:实例序号，实例序号从 0 开始。"); }
        if (k == "distribcell") help = uiText("填写一个栅元编号，各重复实例将分别计分。");
        if (grid) help = uiText("各轴分别填写递增的网格边界。");
        if (fn) help = uiText("每个能量点对应一个响应系数。");
        hint->setText(help);
        auto object = same ? output : QJsonObject{};
        auto v = object["bins"];
        if (same && v.isArray()) initial = join(v.toArray());
        if (same && v.isDouble()) initial = QString::number(v.toDouble(), 'g', 17);
        if (same && k == "cellinstance") {
            QStringList pairs;
            for (auto entry : v.toArray()) { auto pair = entry.toArray(); pairs << QString("%1:%2").arg(pair.at(0).toInt()).arg(pair.at(1).toInt()); }
            initial = pairs.join(", ");
        }
        if (same && k == "distribcell" && object.contains("cell")) initial = QString::number(object["cell"].toInt());
        if (same && fn) initial = join(object["energy"].toArray());
        auto m = object["mesh"].toObject();
        if (grid) initial = join(m.value(cyl || sph ? "r_grid" : "x_grid").toArray({0, 1, 2}));
        bins->setText(initial);
        secondary->setText(same && fn ? join(object["y"].toArray()) : "0, 1, 1, 0");
        interpolation->setCurrentText(object["interpolation"].toString("linear-linear"));
        order->setValue(object["order"].toInt(1));
        cosine->setCurrentText(object["cosine"].toString("particle"));
        axis->setCurrentText(object["axis"].toString("x"));
        if (spatial) params->setText(join({object["minimum"].toDouble(-1), object["maximum"].toDouble(1)}));
        if (zernike) params->setText(join({object["x"].toDouble(), object["y"].toDouble(), object["r"].toDouble(1)}));
        if (grid) {
            axis2->setText(join(m.value(sph ? "theta_grid" : cyl ? "phi_grid" : "y_grid")
                .toArray(sph ? QJsonArray{0, std::acos(-1.)} : cyl ? QJsonArray{0, 2*std::acos(-1.)} : QJsonArray{0, 1, 2})));
            axis3->setText(join(m.value(sph ? "phi_grid" : "z_grid").toArray(sph ? QJsonArray{0, 2*std::acos(-1.)} : QJsonArray{0, 1, 2})));
            params->setText(join(m.value("origin").toArray({0,0,0})));
        }
    };
    QObject::connect(type, &QComboBox::currentIndexChanged, &dialog, update);
    update();
    buttons(dialog, layout, [&] {
        auto k = type->currentData().toString();
        QJsonObject f = k == original ? output : QJsonObject{};
        f["type"] = k;
        const double inf = std::numeric_limits<double>::infinity(), pi = std::acos(-1.);
        if (k.startsWith("mesh.")) {
            auto m = f["mesh"].toObject();
            bool spherical = k == "mesh.spherical", rect = k == "mesh.rectilinear";
            auto a = numericList(bins->text()), b = numericList(axis2->text()), c = numericList(axis3->text());
            edges(a, rect ? -inf : 0, inf);
            edges(b, rect ? -inf : 0, spherical ? pi : rect ? inf : 2*pi);
            edges(c, spherical ? 0 : -inf, spherical ? 2*pi : inf);
            m["type"] = k.mid(5); m[rect ? "x_grid" : "r_grid"] = a;
            m[spherical ? "theta_grid" : rect ? "y_grid" : "phi_grid"] = b;
            m[spherical ? "phi_grid" : "z_grid"] = c;
            if (!rect) { auto origin = numericList(params->text()); check(origin.size() == 3, uiText("原点需要三个坐标。")); m["origin"] = origin; }
            f["type"] = "mesh"; f["mesh"] = m;
        } else if (k == "energyfunction") {
            auto energy = numericList(bins->text()), y = numericList(secondary->text());
            edges(energy, 0, inf);
            check(energy.size() == y.size(), uiText("能量点与响应系数数量必须一致。"));
            auto scheme = interpolation->currentText();
            check(energy.size() >= (scheme == "cubic" ? 4 : scheme == "quadratic" ? 3 : 2), uiText("插值方式需要更多数据点。"));
            if (scheme.endsWith("-log")) check(energy.at(0).toDouble()>0, uiText("对数能量插值需要正能量。"));
            if (scheme.startsWith("log-")) for (auto val : y) check(val.toDouble()>0, uiText("对数响应插值需要正响应系数。"));
            f["energy"] = energy; f["y"] = y; f["interpolation"] = scheme;
        } else if (k.contains("legendre") || k.startsWith("zernike") || k == "sphericalharmonics") {
            f["order"] = order->value();
            if (k == "sphericalharmonics") f["cosine"] = cosine->currentText();
            if (k == "spatiallegendre") {
                auto p = numericList(params->text()); check(p.size() == 2 && p[1].toDouble() > p[0].toDouble(), uiText("最大坐标须大于最小坐标。"));
                f["axis"] = axis->currentText(); f["minimum"] = p[0]; f["maximum"] = p[1];
            }
            if (k.startsWith("zernike")) {
                auto p = numericList(params->text()); check(p.size() == 3 && p[2].toDouble() > 0, uiText("请填写圆心和正半径。"));
                f["x"] = p[0]; f["y"] = p[1]; f["r"] = p[2];
            }
        } else if (k == "particle" || k == "parentnuclide") {
            auto list = parseConfigurationList(bins->text()); check(!list.isEmpty(), uiText("请至少填写一种粒子或核素。")); f["bins"] = list;
        } else if (k == "cellinstance") {
            QJsonArray pairs;
            for (const auto& key : bins->text().split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts)) {
                auto fields = key.split(':'); check(fields.size() == 2, uiText("实例用 栅元:实例序号 表示。"));
                auto ids = numericList(fields.join(",")); check(ids.size() == 2, uiText("实例需要两个整数。")); integers(ids, 0); pairs.append(ids);
            }
            check(!pairs.isEmpty(), uiText("请填写栅元实例。")); f["bins"] = pairs;
        } else {
            auto list = numericList(bins->text());
            bool angle = k == "mu" || k == "musurface" || k == "polar" || k == "azimuthal";
            if (angle && list.size() == 1) integers(list, 1);
            else if (k == "mu" || k == "musurface") edges(list, -1, 1);
            else if (k == "polar") edges(list, 0, pi);
            else if (k == "azimuthal") edges(list, -pi, pi);
            else if (k == "weight") edges(list, -inf, inf);
            else if (k.startsWith("energy") || k == "time") edges(list, 0, inf);
            else integers(list, k == "delayedgroup" ? 1 : 0);
            if (k == "distribcell") { check(list.size() == 1, uiText("仅能指定一个栅元。")); f["cell"] = list.first(); f.remove("bins"); }
            else if (angle && list.size() == 1) f["bins"] = list.first();
            else f["bins"] = list;
        }
        output = f;
    });
    return dialog.exec() == QDialog::Accepted;
}

inline bool editTrigger(QWidget* parent, QJsonObject& output, const QJsonArray& scores)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText("统计精度触发器"));
    auto layout = new QVBoxLayout(&dialog);
    auto form = new QFormLayout;
    layout->addLayout(form);
    auto type = new QComboBox;
    type->addItem(uiText("相对标准差"), "rel_err"); type->addItem(uiText("标准差"), "std_dev"); type->addItem(uiText("方差"), "variance");
    type->setCurrentIndex(qMax(0, type->findData(output.value("type").toString("rel_err"))));
    auto threshold = new QLineEdit(QString::number(output.value("threshold").toDouble(.05), 'g', 17));
    threshold->setObjectName("triggerThreshold");
    auto picks = new QListWidget;
    auto subset = output.value("scores").toArray({"all"});
    auto all = new QCheckBox(uiText("全部计分项"));
    all->setChecked(subset.contains("all"));
    for (const auto& name : scores) {
        auto row = new QListWidgetItem(name.toString(), picks);
        row->setCheckState(subset.contains(name) ? Qt::Checked : Qt::Unchecked);
    }
    picks->setDisabled(all->isChecked());
    QObject::connect(all, &QCheckBox::toggled, picks, &QWidget::setDisabled);
    auto ignore = new QCheckBox(uiText("检查精度时忽略零计分箱"));
    ignore->setChecked(output.value("ignore_zeros").toBool());
    form->addRow(uiText("精度判据"), type); form->addRow(uiText("阈值"), threshold);
    form->addRow(uiText("适用计分项"), all); form->addRow(picks); form->addRow(ignore);
    buttons(dialog, layout, [&] {
        auto v = scalar(threshold); check(v > 0, uiText("触发阈值必须大于零。"));
        QJsonArray targets;
        if (all->isChecked()) targets.append("all");
        else for (int i=0; i<picks->count(); ++i) if (picks->item(i)->checkState() == Qt::Checked) targets.append(picks->item(i)->text());
        check(!targets.isEmpty(), uiText("请选择至少一个计分项。"));
        output["type"] = type->currentData().toString(); output["threshold"] = v;
        output["scores"] = targets; output["ignore_zeros"] = ignore->isChecked();
    });
    return dialog.exec() == QDialog::Accepted;
}

inline bool editDerivative(QWidget* parent, QJsonObject& output)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(uiText("微扰导数"));
    auto layout = new QVBoxLayout(&dialog);
    auto form = new QFormLayout;
    layout->addLayout(form);
    auto variable = new QComboBox;
    variable->setObjectName("derivativeVariable");
    variable->addItem(uiText("材料密度"), "density"); variable->addItem(uiText("核素原子数密度"), "nuclide_density");
    variable->addItem(uiText("温度"), "temperature");
    variable->setCurrentIndex(qMax(0, variable->findData(output.value("variable").toString())));
    auto material = new QSpinBox; material->setRange(1, std::numeric_limits<int>::max());
    material->setValue(output.value("material").toInt(1)); material->setObjectName("derivativeMaterial");
    auto nuclide = new QLineEdit(output.value("nuclide").toString());
    nuclide->setPlaceholderText(uiText("例如 O16")); nuclide->setObjectName("derivativeNuclide");
    form->addRow(uiText("求导变量"), variable); form->addRow(uiText("材料编号"), material); form->addRow(uiText("核素"), nuclide);
    auto state = [=]{ form->setRowVisible(nuclide, variable->currentData() == "nuclide_density"); };
    QObject::connect(variable, &QComboBox::currentIndexChanged, &dialog, state); state();
    buttons(dialog, layout, [&] {
        auto v = variable->currentData().toString();
        if (v == "nuclide_density") {
            auto n = nuclide->text().trimmed();
            check(QRegularExpression("^[A-Z][a-z]?[0-9]+(?:_m[0-9]+)?$").match(n).hasMatch(), uiText("请填写 GNDS 核素名。"));
            output["nuclide"] = n;
        } else output.remove("nuclide");
        output["material"] = material->value(); output["variable"] = v;
    });
    return dialog.exec() == QDialog::Accepted;
}

class EditorPage : public QWidget {
public:
    EditorPage(QPlainTextEdit* filterText, QPlainTextEdit* settingsText, QLineEdit* scoresText) :
        filters(filterText), settings(settingsText), scores(scoresText)
    {
        auto layout = new QVBoxLayout(this);
        filterList = section(layout, uiText("补充过滤器"), "Filter", [this](int action){ changeList(true, action); });
        triggerList = section(layout, uiText("精度触发器"), "Trigger", [this](int action){ changeList(false, action); });
        auto deriv = new QHBoxLayout;
        derivative = new QLabel; derivative->setWordWrap(true); deriv->addWidget(derivative, 1);
        auto edit = new QPushButton(uiText("设置导数")); edit->setObjectName("editDerivative");
        auto remove = new QPushButton(uiText("清除导数")); deriv->addWidget(edit); deriv->addWidget(remove);
        layout->addLayout(deriv);
        auto density = new QComboBox;
        density->setObjectName("multiplyDensity");
        density->addItems({uiText("采用 OpenMC 默认值"), uiText("乘以原子数密度"), uiText("不乘原子数密度")});
        auto form = new QFormLayout; form->addRow(uiText("反应率计分"), density); layout->addLayout(form);
        connect(edit, &QPushButton::clicked, this, [this] { guarded([this] {
            auto options = read(settings, false).object();
            auto d = options["derivative"].toObject();
            if (editDerivative(this, d)) { options["derivative"] = d; store(settings, options); }
        }); });
        connect(remove, &QPushButton::clicked, this, [this] { guarded([this] {
            auto options = read(settings, false).object();
            options.remove("derivative"); store(settings, options);
        }); });
        connect(density, &QComboBox::activated, this, [this](int index) { guarded([this, index] {
            auto options = read(settings, false).object();
            if (index) options["multiply_density"] = index == 1; else options.remove("multiply_density");
            store(settings, options);
        }); });
        auto refresh = [this, remove, density] {
            QJsonParseError error;
            auto fd = QJsonDocument::fromJson(filters->toPlainText().toUtf8(), &error);
            filterList->clear();
            if (!fd.isArray()) filterList->addItem(uiText("请先在高级 JSON 页修正过滤器数组。"));
            for (const auto& v : fd.array()) {
                auto f = v.toObject(); auto k = f["type"].toString();
                QString detail;
                if (k == "mesh") detail = f["mesh"].toObject()["type"].toString("regular");
                else if (f.contains("order")) detail = QString(uiText("%1 阶")).arg(f["order"].toInt());
                else if (k == "energyfunction") detail = QString(uiText("%1 个响应点")).arg(f["energy"].toArray().size());
                else if (k == "cellinstance") detail = QString(uiText("%1 个实例")).arg(f["bins"].toArray().size());
                else if (k == "distribcell" && f.contains("cell")) detail = QString::number(f["cell"].toInt());
                else if (f["bins"].isDouble()) detail = QString::number(f["bins"].toInt());
                else detail = join(f["bins"].toArray());
                auto row = new QListWidgetItem(k + "    " + detail, filterList);
                row->setToolTip(detail);
            }
            auto sd = QJsonDocument::fromJson(settings->toPlainText().toUtf8(), &error);
            triggerList->clear();
            if (!sd.isObject()) triggerList->addItem(uiText("请先在高级 JSON 页修正附加参数。"));
            auto p = sd.object();
            for (const auto& value : p["triggers"].toArray()) {
                auto t = value.toObject();
                triggerList->addItem(t["type"].toString() + " ≤ " + QString::number(t["threshold"].toDouble(), 'g', 9) +
                                     "    " + join(t.value("scores").toArray({"all"})));
            }
            auto d = p["derivative"].toObject();
            derivative->setText(d.isEmpty() ? uiText("微扰导数未启用") :
                QString(uiText("微扰导数   %1 · 材料 %2   %3")).arg(d["variable"].toString()).arg(d["material"].toInt()).arg(d["nuclide"].toString()));
            remove->setEnabled(!d.isEmpty());
            density->setCurrentIndex(p.contains("multiply_density") ? (p["multiply_density"].toBool() ? 1 : 2) : 0);
        };
        connect(filters, &QPlainTextEdit::textChanged, this, refresh);
        connect(settings, &QPlainTextEdit::textChanged, this, refresh);
        refresh();
    }
private:
    QPlainTextEdit *filters, *settings;
    QLineEdit* scores;
    QListWidget *filterList, *triggerList;
    QLabel* derivative;

    static QJsonDocument read(QPlainTextEdit* edit, bool array) {
        auto d = QJsonDocument::fromJson(edit->toPlainText().toUtf8());
        check(array ? d.isArray() : d.isObject(), uiText("请先修正高级 JSON 页中的内容。"));
        return d;
    }
    template<class T> static void store(QPlainTextEdit* edit, const T& value) {
        edit->setPlainText(QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Indented)));
    }
    void guarded(std::function<void()> fn) {
        try { fn(); } catch (const std::exception& e) { QMessageBox::warning(this, uiText("参数错误"), QString::fromUtf8(e.what())); }
    }
    QListWidget* section(QVBoxLayout* layout, const QString& title, const QString& key, std::function<void(int)> action) {
        auto group = new QGroupBox(title);
        auto body = new QVBoxLayout(group);
        auto list = new QListWidget; list->setObjectName("tally" + key + "List");
        body->addWidget(list);
        auto row = new QHBoxLayout;
        QStringList labels{uiText("添加"), uiText("编辑"), uiText("删除"), uiText("上移"), uiText("下移")};
        QStringList keys{"add", "edit", "remove", "up", "down"};
        for (int i=0; i<labels.size(); ++i) {
            auto button = new QPushButton(labels[i]); button->setObjectName(keys[i]+key);
            row->addWidget(button);
            connect(button, &QPushButton::clicked, this, [action, i]{ action(i); });
            if (i) {
                button->setEnabled(false);
                connect(list, &QListWidget::currentRowChanged, button, [=](int r) {
                    button->setEnabled(r >= 0 && (i != 3 || r > 0) && (i != 4 || r+1 < list->count()));
                });
            }
        }
        connect(list, &QListWidget::itemDoubleClicked, this, [action]{ action(1); });
        body->addLayout(row); layout->addWidget(group);
        return list;
    }
    void changeList(bool filter, int action) {
        guarded([&] {
            auto options = filter ? QJsonObject{} : read(settings, false).object();
            auto array = filter ? read(filters, true).array() : options["triggers"].toArray();
            auto list = filter ? filterList : triggerList;
            int row = action == 0 ? array.size() : list->currentRow();
            if (action != 0 && (row < 0 || row >= array.size())) return;
            if (action < 2) {
                auto value = action == 0 ? QJsonObject{} : array.at(row).toObject();
                bool ok = filter ? editFilter(this, value) : editTrigger(this, value, parseConfigurationList(scores->text()));
                if (!ok) return;
                if (action == 0) array.append(value); else array[row] = value;
            } else if (action == 2) array.removeAt(row);
            else {
                int target = row + (action == 3 ? -1 : 1);
                if (target < 0 || target >= array.size()) return;
                auto item = array.takeAt(row); array.insert(target, item); row = target;
            }
            if (filter) store(filters, array);
            else { if (array.isEmpty()) options.remove("triggers"); else options["triggers"] = array; store(settings, options); }
            list->setCurrentRow(qMin(row, int(array.size())-1));
        });
    }
};
}
