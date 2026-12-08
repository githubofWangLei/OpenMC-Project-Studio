#include "StudioLanguage.h"
#include "GeometryTasks.h"

#include <QtWidgets>
#include <QDomDocument>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace {
using Domains = QMap<int, QString>;

QJsonObject readObject(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QJsonObject geometryIdentity(const QJsonObject& cfg)
{
    auto mode = cfg["geometryMode"].toString();
    if (mode == "xml") {
        QDomDocument doc;
        if (!doc.setContent(cfg["geometryXml"].toString())) return {};
        return {{"mode", mode}, {"geometryXml", doc.toString(-1)}};
    }
    if (mode != "csg") return {};
    QJsonArray solids;
    for (const auto& item : cfg["bodies"].toArray()) {
        auto body = item.toObject();
        if (body["role"] == "profile") continue;
        if (!body.contains("csg")) return {};
        solids.append(QJsonObject{{"id", body["cellId"]}, {"region", body["csg"]}});
    }
    if (solids.isEmpty()) return {};
    return {{"mode", mode}, {"solids", solids}, {"world", cfg["world"]}, {"center", cfg["worldCenter"]}};
}

QComboBox* choices(QFormLayout* layout, const QString& key, const QString& label,
                   std::initializer_list<QPair<QString, QString>> options)
{
    auto box = new QComboBox;
    box->setObjectName(key);
    for (const auto& option : options) box->addItem(option.first, option.second);
    layout->addRow(label, box);
    return box;
}

void selectValue(QComboBox* box, const QString& value)
{
    box->setCurrentIndex(std::max(0, box->findData(value)));
}

QDoubleSpinBox* realField()
{
    auto field = new QDoubleSpinBox;
    field->setRange(-1e30, 1e30);
    field->setDecimals(8);
    field->setKeyboardTracking(false);
    field->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    field->setMinimumWidth(70);
    return field;
}

struct Coordinates {
    QWidget* widget = nullptr;
    QVector<QDoubleSpinBox*> fields;
    Coordinates() = default;
    Coordinates(QFormLayout* form, const QString& label, const QString& key) {
        widget = new QWidget;
        auto row = new QHBoxLayout(widget);
        row->setContentsMargins(0, 0, 0, 0);
        for (auto axis : QString("XYZ")) {
            auto field = realField();
            field->setObjectName(key + axis);
            field->setPrefix(QString(axis) + " ");
            row->addWidget(field);
            fields.append(field);
        }
        form->addRow(label, widget);
    }
    QJsonArray value() const {
        QJsonArray result;
        for (auto field : fields) result.append(field->value());
        return result;
    }
    void set(const QJsonArray& values) {
        for (int i = 0; i < fields.size(); ++i) fields[i]->setValue(values.at(i).toDouble());
    }
};

struct Bounds {
    QFormLayout* layout = nullptr;
    QCheckBox* automatic = nullptr;
    Coordinates lower, upper;
    void build(QFormLayout* form, const QString& key) {
        layout = form;
        automatic = new QCheckBox(uiText("采用 OpenMC 模型全局包围盒"));
        automatic->setObjectName(key + "AutoBounds");
        form->addRow(uiText("空间范围"), automatic);
        lower = Coordinates(form, uiText("下边界 (cm)"), key + "Lower");
        upper = Coordinates(form, uiText("上边界 (cm)"), key + "Upper");
    }
    void set(const QJsonObject& options) {
        automatic->setChecked(options["autoBounds"].toBool(true));
        lower.set(options["lower"].toArray({-10, -10, -10}));
        upper.set(options["upper"].toArray({10, 10, 10}));
    }
    QJsonObject value() const {
        return {{"autoBounds", automatic->isChecked()}, {"lower", lower.value()}, {"upper", upper.value()}};
    }
    void refresh() {
        layout->setRowVisible(lower.widget, !automatic->isChecked());
        layout->setRowVisible(upper.widget, !automatic->isChecked());
    }
};

struct Picker {
    QWidget* widget = nullptr;
    QLineEdit* filter = nullptr;
    QListWidget* list = nullptr;
    QSet<int> ids;
    void build(QFormLayout* form, const QString& key, const QString& label) {
        widget = new QWidget;
        auto layout = new QVBoxLayout(widget);
        layout->setContentsMargins(0, 0, 0, 0);
        filter = new QLineEdit;
        filter->setPlaceholderText(uiText("按编号或名称筛选"));
        layout->addWidget(filter);
        list = new QListWidget;
        list->setObjectName(key);
        list->setMaximumHeight(130);
        layout->addWidget(list);
        auto hint = new QLabel(uiText("可勾选多项。留空时使用全部适用对象。"));
        hint->setWordWrap(true);
        layout->addWidget(hint);
        form->addRow(label, widget);
        QObject::connect(filter, &QLineEdit::textChanged, widget, [this]{ applyFilter(); });
    }
    void applyFilter() {
        for (int i = 0; i < list->count(); ++i) {
            auto item = list->item(i);
            item->setHidden(!item->text().contains(filter->text().trimmed(), Qt::CaseInsensitive));
        }
    }
    void fill(const Domains& domains) {
        QSignalBlocker block(list);
        list->clear();
        auto all = domains;
        for (int id : ids) if (!all.contains(id)) all[id] = uiText("当前对象列表中未找到");
        for (auto it = all.cbegin(); it != all.cend(); ++it) {
            auto item = new QListWidgetItem(QString("%1   %2").arg(it.key()).arg(it.value()), list);
            item->setData(Qt::UserRole, it.key());
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(ids.contains(it.key()) ? Qt::Checked : Qt::Unchecked);
        }
        applyFilter();
    }
    void set(const QJsonArray& values) {
        ids.clear();
        for (const auto& value : values) ids.insert(value.toInt());
    }
    QJsonArray value() const {
        auto sorted = ids.values();
        std::sort(sorted.begin(), sorted.end());
        QJsonArray result;
        for (int id : sorted) result.append(id);
        return result;
    }
};

class PlotPreview : public QWidget {
public:
    QImage image;
    std::function<void(QPoint)> picked;
    PlotPreview() {
        setMinimumHeight(175);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setObjectName("geometryPlotPreview");
    }
protected:
    QRect imageRect() const {
        if (image.isNull()) return {};
        auto size = image.size().scaled(contentsRect().size(), Qt::KeepAspectRatio);
        return QRect(QPoint((width()-size.width())/2, (height()-size.height())/2), size);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette().brush(QPalette::Base));
        if (!image.isNull()) painter.drawImage(imageRect(), image);
    }
    void mousePressEvent(QMouseEvent* event) override {
        auto rect = imageRect();
        auto point = event->position().toPoint();
        if (picked && rect.contains(point) && event->button() == Qt::LeftButton)
            picked({int(qint64(point.x()-rect.x()) * image.width() / rect.width()),
                    int(qint64(point.y()-rect.y()) * image.height() / rect.height())});
    }
};

QWidget* scrollPage(QWidget* page)
{
    auto scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(page);
    return scroll;
}

QString numbers(const QJsonArray& values)
{
    QStringList parts;
    for (const auto& value : values) parts << QString::number(value.toDouble(), 'g', 8);
    return parts.join(", ");
}
}

struct GeometryTasks::Ui {
    QTabWidget* tabs;
    QFormLayout* plotForm;
    QComboBox *domain, *plotType, *basis, *color, *outputList;
    Picker volumePicker, plotPicker;
    Bounds volumeBounds, plotBounds;
    QSpinBox* samples;
    QDoubleSpinBox* volumeError;
    QList<QSpinBox*> pixels, voxels;
    QWidget *pixelsRow, *voxelsRow;
    QCheckBox *manualSlice, *overlaps, *autoCamera;
    QDoubleSpinBox *sliceCoord, *opacity;
    Coordinates camera, target;
    PlotPreview* preview;
    QTableWidget* table;
    QLabel *summary, *probe;
    QPushButton *apply, *openArtifact, *openFolder;
    QMap<QString, Domains> domains;
    QJsonObject identity, runIdentity, result, plot;
    QString runFolder;
    bool loading = false;
};

GeometryTasks::GeometryTasks(QWidget* parent) : QWidget(parent), ui(std::make_unique<Ui>())
{
    auto outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    ui->tabs = new QTabWidget;
    ui->tabs->setObjectName("geometryTaskTabs");
    outer->addWidget(ui->tabs);
    auto volume = new QWidget;
    auto volumeLayout = new QVBoxLayout(volume);
    auto vf = new QFormLayout;
    volumeLayout->addLayout(vf);
    ui->domain = choices(vf, "geometryVolumeDomain", uiText("体积计算域"), {{uiText("栅元"), "cell"}, {uiText("材料"), "material"}, {"Universe", "universe"}});
    ui->volumePicker.build(vf, "geometryVolumeDomains", uiText("对象"));
    ui->samples = new QSpinBox;
    ui->samples->setRange(1, std::numeric_limits<int>::max());
    ui->samples->setGroupSeparatorShown(true);
    ui->samples->setObjectName("geometryVolumeSamples");
    vf->addRow(uiText("每轮采样点数"), ui->samples);
    ui->volumeError=new QDoubleSpinBox;ui->volumeError->setRange(0,100);ui->volumeError->setDecimals(4);
    ui->volumeError->setSpecialValueText(uiText("固定采样点数"));ui->volumeError->setSuffix(" %");
    vf->addRow(uiText("目标相对标准差"),ui->volumeError);
    ui->volumeBounds.build(vf, "geometryVolume");
    auto volumeRun = new QPushButton(uiText("运行随机体积计算"));
    volumeRun->setObjectName("runKernelVolume");
    volumeLayout->addWidget(volumeRun);
    volumeLayout->addStretch();
    ui->tabs->addTab(scrollPage(volume), uiText("随机体积"));

    auto plot = new QWidget;
    auto plotLayout = new QVBoxLayout(plot);
    auto pf = ui->plotForm = new QFormLayout;
    plotLayout->addLayout(pf);
    ui->plotType = choices(pf, "geometryPlotType", uiText("绘图方式"), {{uiText("二维切片"), "slice"}, {uiText("三维体素"), "voxel"},
                                                          {uiText("实体光线追踪"), "solid"}, {uiText("线框光线追踪"), "wireframe"},
                                                          {uiText("导入的绘图定义"), "imported"}});
    ui->color = choices(pf, "geometryPlotColor", uiText("着色依据"), {{uiText("栅元"), "cell"}, {uiText("材料"), "material"}});
    ui->basis = choices(pf, "geometryPlotBasis", uiText("切片平面"), {{"XY", "xy"}, {"XZ", "xz"}, {"YZ", "yz"}});
    ui->manualSlice = new QCheckBox(uiText("指定法向坐标 (cm)"));
    ui->sliceCoord = realField();
    ui->sliceCoord->setObjectName("geometrySliceCoord");
    pf->addRow(ui->manualSlice, ui->sliceCoord);
    ui->overlaps = new QCheckBox(uiText("用品红色标出切片采样点的几何重叠"));
    pf->addRow(ui->overlaps);
    auto dimensions = [&](const QString& key, const QString& label, QList<QSpinBox*>& dims, int n) {
        auto row = new QWidget;
        auto layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        for (int i = 0; i < n; ++i) {
            auto field = new QSpinBox;
            field->setRange(1, std::numeric_limits<int>::max());
            field->setObjectName(key + QString::number(i));
            layout->addWidget(field);
            dims.append(field);
        }
        pf->addRow(label, row);
        return row;
    };
    ui->pixelsRow = dimensions("geometryPixels", uiText("图像宽 × 高 (px)"), ui->pixels, 2);
    ui->voxelsRow = dimensions("geometryVoxels", uiText("体素数 X × Y × Z"), ui->voxels, 3);
    ui->plotBounds.build(pf, "geometryPlot");
    ui->autoCamera = new QCheckBox(uiText("自动设置视点和观察目标"));
    pf->addRow(ui->autoCamera);
    ui->camera = Coordinates(pf, uiText("视点 (cm)"), "geometryCamera");
    ui->target = Coordinates(pf, uiText("观察目标 (cm)"), "geometryTarget");
    ui->opacity = realField();
    ui->opacity->setMinimum(0);
    pf->addRow(uiText("线框衰减系数 (cm⁻¹)"), ui->opacity);
    ui->plotPicker.build(pf, "geometryRayDomains", uiText("投影对象"));
    auto plotRun = new QPushButton(uiText("运行内核绘图"));
    plotRun->setObjectName("runKernelPlot");
    plotLayout->addWidget(plotRun);
    plotLayout->addStretch();
    ui->tabs->addTab(scrollPage(plot), uiText("内核绘图"));

    auto result = new QWidget;
    auto layout = new QVBoxLayout(result);
    ui->summary = new QLabel;
    ui->summary->setWordWrap(true);
    ui->summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(ui->summary);
    ui->outputList = new QComboBox;
    ui->outputList->setObjectName("geometryPlotOutput");
    layout->addWidget(ui->outputList);
    ui->preview = new PlotPreview;
    ui->preview->picked = [this](QPoint p){ inspectPixel(p); };
    layout->addWidget(ui->preview, 2);
    ui->probe = new QLabel;
    ui->probe->setObjectName("geometryPixelReadout");
    ui->probe->setWordWrap(true);
    layout->addWidget(ui->probe);
    ui->table = new QTableWidget;
    ui->table->setObjectName("geometryResultsTable");
    ui->table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->table->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ui->table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(ui->table, 1);
    auto buttons = new QHBoxLayout;
    ui->apply = new QPushButton(uiText("采用选中栅元的体积"));
    ui->apply->setObjectName("applyKernelVolumes");
    ui->openArtifact = new QPushButton(uiText("打开结果文件"));
    ui->openFolder = new QPushButton(uiText("打开任务目录"));
    buttons->addWidget(ui->apply);
    buttons->addWidget(ui->openArtifact);
    buttons->addWidget(ui->openFolder);
    layout->addLayout(buttons);
    ui->tabs->addTab(result, uiText("几何核查结果"));
    connect(ui->apply, &QPushButton::clicked, this, &GeometryTasks::transferVolumes);
    connect(ui->table,&QTableWidget::cellDoubleClicked,this,[this](int r,int){
        if(ui->result["task"]!="kernel-volume")return;
        auto atoms=ui->result["rows"].toArray().at(r).toObject()["atoms"].toObject();
        QStringList rows;
        for(auto it=atoms.begin();it!=atoms.end();++it){auto v=it.value().toArray();rows<<QString("%1    %2 ± %3").arg(it.key(),QString::number(v[0].toDouble(),'g',8),QString::number(v[1].toDouble(),'g',5));}
        QDialog dialog(this);dialog.setWindowTitle(uiText("核素原子数与标准差"));auto layout=new QVBoxLayout(&dialog);auto text=new QPlainTextEdit(rows.join('\n'));text->setReadOnly(true);layout->addWidget(text);dialog.resize(440,320);dialog.exec();
    });
    connect(ui->table, &QTableWidget::itemSelectionChanged, this, &GeometryTasks::updateControls);
    connect(ui->openArtifact, &QPushButton::clicked, this, [this] {
        auto item = ui->plot.isEmpty() ? ui->result : ui->plot;
        QString name = item["vtk"].toString(item["table"].toString(item["artifact"].toString()));
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(ui->runFolder).absoluteFilePath(name)));
    });
    connect(ui->openFolder, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(ui->runFolder));
    });
    connect(ui->outputList, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index >= 0) showPlot(ui->outputList->itemData(index).toJsonObject());
    });
    connect(volumeRun, &QPushButton::clicked, this, [this]{ emit taskRequested("kernel-volume"); });
    connect(plotRun, &QPushButton::clicked, this, [this]{ emit taskRequested("kernel-plot"); });
    for (auto field : findChildren<QDoubleSpinBox*>())
        connect(field, &QDoubleSpinBox::valueChanged, this, [this]{ if (!ui->loading) emit changed(); });
    for (auto field : findChildren<QSpinBox*>())
        connect(field, &QSpinBox::valueChanged, this, [this]{ if (!ui->loading) emit changed(); });
    for (auto box : findChildren<QCheckBox*>())
        connect(box, &QCheckBox::toggled, this, [this] {
            if (!ui->loading) { updateControls(); emit changed(); }
        });
    for (auto box : {ui->domain, ui->plotType, ui->color, ui->basis})
        connect(box, &QComboBox::currentIndexChanged, this, [this, box] {
            if (ui->loading) return;
            if (box == ui->domain) ui->volumePicker.ids.clear();
            if (box == ui->color) ui->plotPicker.ids.clear();
            updateSelectionLists();
            updateControls();
            emit changed();
        });
    for (auto picker : {&ui->volumePicker, &ui->plotPicker})
        connect(picker->list, &QListWidget::itemChanged, this, [this, picker](QListWidgetItem* item) {
            int id = item->data(Qt::UserRole).toInt();
            if (item->checkState() == Qt::Checked) picker->ids.insert(id);
            else picker->ids.remove(id);
            if (!ui->loading) emit changed();
        });
    setValue({});
    showResults({});
}

GeometryTasks::~GeometryTasks() = default;

QJsonObject GeometryTasks::value() const
{
    auto volume = ui->volumeBounds.value();
    volume["domain"] = ui->domain->currentData().toString();
    volume["ids"] = ui->volumePicker.value();
    volume["samples"] = ui->samples->value();
    volume["relativeErrorTarget"]=ui->volumeError->value()/100.;
    auto plot = ui->plotBounds.value();
    plot["type"] = ui->plotType->currentData().toString();
    plot["colorBy"] = ui->color->currentData().toString();
    plot["basis"] = ui->basis->currentData().toString();
    if (ui->manualSlice->isChecked()) plot["sliceCoord"] = ui->sliceCoord->value();
    plot["overlaps"] = ui->overlaps->isChecked();
    QJsonArray pixels, voxels;
    for (auto field : ui->pixels) pixels.append(field->value());
    for (auto field : ui->voxels) voxels.append(field->value());
    plot["pixels"] = pixels;
    plot["voxels"] = voxels;
    plot["ids"] = ui->plotPicker.value();
    plot["autoCamera"] = ui->autoCamera->isChecked();
    plot["camera"] = ui->camera.value();
    plot["lookAt"] = ui->target.value();
    plot["opacity"] = ui->opacity->value();
    return {{"volume", volume}, {"plot", plot}};
}

void GeometryTasks::setValue(const QJsonObject& options)
{
    ui->loading = true;
    const auto volume = options["volume"].toObject();
    const auto plot = options["plot"].toObject();
    selectValue(ui->domain, volume["domain"].toString("cell"));
    ui->volumePicker.set(volume["ids"].toArray());
    ui->samples->setValue(volume["samples"].toInt(1000000));
    ui->volumeError->setValue(volume["relativeErrorTarget"].toDouble()*100.);
    ui->volumeBounds.set(volume);
    selectValue(ui->plotType, plot["type"].toString("slice"));
    selectValue(ui->color, plot["colorBy"].toString("cell"));
    selectValue(ui->basis, plot["basis"].toString("xy"));
    ui->manualSlice->setChecked(plot["sliceCoord"].isDouble());
    ui->sliceCoord->setValue(plot["sliceCoord"].toDouble());
    ui->overlaps->setChecked(plot["overlaps"].toBool(false));
    ui->plotBounds.set(plot);
    for (int i = 0; i < ui->pixels.size(); ++i)
        ui->pixels[i]->setValue(plot["pixels"].toArray().at(i).toInt(600));
    for (int i = 0; i < ui->voxels.size(); ++i)
        ui->voxels[i]->setValue(plot["voxels"].toArray().at(i).toInt(80));
    ui->autoCamera->setChecked(plot["autoCamera"].toBool(true));
    ui->camera.set(plot["camera"].toArray({15, -20, 12}));
    ui->target.set(plot["lookAt"].toArray({0, 0, 0}));
    ui->opacity->setValue(plot["opacity"].toDouble(0.15));
    ui->plotPicker.set(plot["ids"].toArray());
    ui->loading = false;
    updateSelectionLists();
    updateControls();
}

void GeometryTasks::setDomains(const QJsonObject& cfg)
{
    QMap<QString, Domains> domains;
    for (const auto& row : cfg["materials"].toArray()) {
        auto material = row.toObject();
        domains["material"].insert(material["id"].toInt(), material["name"].toString());
    }
    if (cfg["geometryMode"] == "xml") {
        QDomDocument doc;
        doc.setContent(cfg["geometryXml"].toString());
        auto cells = doc.elementsByTagName("cell");
        for (int i = 0; i < cells.size(); ++i) {
            auto cell = cells.at(i).toElement();
            domains["cell"][cell.attribute("id").toInt()] = cell.attribute("name");
            domains["universe"][cell.attribute("universe", "0").toInt()] = "";
        }
    } else if (cfg["geometryMode"] == "csg") {
        for (const auto& row : cfg["bodies"].toArray()) {
            auto body = row.toObject();
            if (body["role"] != "profile" && body["cellId"].toInt() > 0)
                domains["cell"][body["cellId"].toInt()] = body["label"].toString();
        }
    }
    QDomDocument plots;
    plots.setContent(cfg["plotsXml"].toString());
    int n = plots.elementsByTagName("plot").size();
    ui->plotType->setItemText(ui->plotType->findData("imported"), QString(uiText("导入的绘图定义 (%1)")).arg(n));
    ui->identity = geometryIdentity(cfg);
    if (domains != ui->domains) {
        ui->domains = domains;
        updateSelectionLists();
    }
    updateControls();
}

void GeometryTasks::updateSelectionLists()
{
    ui->volumePicker.fill(ui->domains.value(ui->domain->currentData().toString()));
    ui->plotPicker.fill(ui->domains.value(ui->color->currentData().toString()));
}

void GeometryTasks::updateControls()
{
    auto plotType = ui->plotType->currentData().toString();
    bool imported = plotType == "imported", slice = plotType == "slice", voxel = plotType == "voxel";
    bool ray = plotType == "solid" || plotType == "wireframe";
    ui->volumeBounds.refresh();
    ui->plotBounds.refresh();
    auto form = ui->plotForm;
    if (form) {
        form->setRowVisible(ui->basis, slice);
        form->setRowVisible(ui->color, !imported);
        form->setRowVisible(ui->manualSlice, slice);
        form->setRowVisible(ui->overlaps, slice);
        form->setRowVisible(ui->pixelsRow, !voxel && !imported);
        form->setRowVisible(ui->voxelsRow, voxel);
        form->setRowVisible(ui->plotBounds.automatic, !imported);
        form->setRowVisible(ui->plotBounds.lower.widget, !imported && !ui->plotBounds.automatic->isChecked());
        form->setRowVisible(ui->plotBounds.upper.widget, !imported && !ui->plotBounds.automatic->isChecked());
        form->setRowVisible(ui->autoCamera, ray);
        form->setRowVisible(ui->camera.widget, ray && !ui->autoCamera->isChecked());
        form->setRowVisible(ui->target.widget, ray && !ui->autoCamera->isChecked());
        form->setRowVisible(ui->plotPicker.widget, ray);
        form->setRowVisible(ui->opacity, plotType == "wireframe");
    }
    ui->sliceCoord->setEnabled(ui->manualSlice->isChecked());
    bool cellResult = ui->result["task"] == "kernel-volume" && ui->result["domain"] == "cell";
    ui->apply->setVisible(cellResult);
    bool matches = !ui->identity.isEmpty() && ui->identity == ui->runIdentity;
    ui->apply->setEnabled(matches && !ui->table->selectedItems().isEmpty());
    ui->apply->setToolTip(matches ? uiText("使用所选栅元的随机体积均值 (cm³)") : uiText("当前工程几何与本次体积任务未能匹配"));
}

void GeometryTasks::showResults(const QString& runFolder)
{
    ui->runFolder = runFolder;
    ui->result = runFolder.isEmpty() ? QJsonObject{} : readObject(QDir(runFolder).filePath("geometry-results.json"));
    ui->runIdentity = ui->result.isEmpty() ? QJsonObject{} : geometryIdentity(readObject(QDir(runFolder).filePath("project.json")));
    ui->plot = {};
    ui->table->clear();
    ui->table->setRowCount(0);
    ui->table->setColumnCount(0);
    ui->table->setVisible(!ui->result.isEmpty());
    ui->preview->image = QImage();
    ui->preview->setVisible(false);
    ui->probe->clear();
    {
        QSignalBlocker block(ui->outputList);
        ui->outputList->clear();
    }
    ui->outputList->setVisible(false);
    ui->openArtifact->setEnabled(!ui->result.isEmpty());
    ui->openFolder->setEnabled(!ui->result.isEmpty());
    if (ui->result.isEmpty()) {
        ui->summary->setText(uiText("完成几何核查后，可在此查看结果。"));
        updateControls();
        return;
    }
    const auto& result = ui->result;
    if (result["task"] == "kernel-volume") {
        QString kind = result["domain"].toString();
        ui->summary->setText(QString(uiText("OpenMC %1 · %2 域 · %3 个采样点\n全局采样范围 (cm)  [%4] 至 [%5]"))
                .arg(result["openmc"].toString(), kind, QString::number(result["samples"].toInt()),
                     numbers(result["lower"].toArray()), numbers(result["upper"].toArray())));
        ui->summary->setText(ui->summary->text()+QString(uiText("  ·  %1 轮")).arg(result["iterations"].toInt(1)));
        ui->table->setColumnCount(6);
        ui->table->setHorizontalHeaderLabels({uiText("编号"), uiText("名称"), uiText("体积 (cm³)"), uiText("标准差 (cm³)"), uiText("相对标准差"),uiText("核素数（双击查看）")});
        auto rows = result["rows"].toArray();
        ui->table->setRowCount(rows.size());
        for (int r = 0; r < rows.size(); ++r) {
            auto row = rows.at(r).toObject();
            auto rel = row["relativeError"];
            QStringList cols{QString::number(row["id"].toInt()), row["name"].toString(),
                             QString::number(row["volumeCm3"].toDouble(), 'g', 10),
                             QString::number(row["stdDevCm3"].toDouble(), 'g', 7),
                             rel.isDouble() ? QString::number(rel.toDouble()*100, 'g', 5) + "%" : uiText("零命中"),QString::number(row["atoms"].toObject().size())};
            for (int c = 0; c < cols.size(); ++c) ui->table->setItem(r, c, new QTableWidgetItem(cols[c]));
            ui->table->item(r, 0)->setData(Qt::UserRole, row.toVariantMap());
        }
        ui->table->resizeColumnsToContents();
        ui->table->selectAll();
    } else {
        auto outputs = result["outputs"].toArray();
        if (outputs.isEmpty()) outputs.append(result);
        {
            QSignalBlocker block(ui->outputList);
            for (const auto& value : outputs) {
                auto plot = value.toObject();
                auto label = QString("Plot %1 · %2").arg(plot["id"].toInt(1)).arg(plot["type"].toString());
                if (!plot["sourceFilename"].toString().isEmpty()) label += " · " + plot["sourceFilename"].toString();
                ui->outputList->addItem(label, plot);
            }
        }
        ui->outputList->setVisible(result["type"] == "imported");
        showPlot(outputs.first().toObject());
    }
    updateControls();
    ui->tabs->setCurrentIndex(2);
}

void GeometryTasks::showPlot(const QJsonObject& plot)
{
    ui->plot = plot;
    auto type = plot["type"].toString();
    ui->summary->setText(QString("OpenMC %1 · %2 · %3\n%4")
            .arg(ui->result["openmc"].toString(), type, numbers(plot["pixels"].toArray()),
                 type == "voxel" ? uiText("预览为 XY 中央体素层，结果文件为完整三维网格 (.vti)。") : plot["artifact"].toString()));
    ui->preview->image = QImage(QDir(ui->runFolder).filePath(plot["preview"].toString())).convertToFormat(QImage::Format_RGB32);
    ui->preview->setVisible(!ui->preview->image.isNull());
    ui->preview->update();
    ui->probe->setText((type == "slice" || type == "voxel") && plot.contains("legend") ? uiText("点击预览可查询坐标和对象编号。") : "");
    ui->table->clear();
    ui->table->setColumnCount(3);
    ui->table->setHorizontalHeaderLabels({uiText("色标"), plot["colorBy"] == "material" ? uiText("材料编号") : uiText("栅元编号"), uiText("名称")});
    auto legend = plot["legend"].toArray();
    ui->table->setRowCount(legend.size());
    for (int i = 0; i < legend.size(); ++i) {
        auto row = legend.at(i).toObject();
        auto swatch = new QTableWidgetItem;
        swatch->setBackground(QColor(row["color"].toString()));
        ui->table->setItem(i, 0, swatch);
        ui->table->setItem(i, 1, new QTableWidgetItem(QString::number(row["id"].toInt())));
        ui->table->setItem(i, 2, new QTableWidgetItem(row["name"].toString()));
    }
    ui->table->setVisible(!legend.isEmpty());
    ui->table->resizeColumnsToContents();
}

void GeometryTasks::inspectPixel(QPoint pixel)
{
    auto plot = ui->plot;
    auto type = plot["type"].toString();
    if ((type != "slice" && type != "voxel") || !plot.contains("legend") || !ui->preview->image.valid(pixel)) return;
    auto imageSize = ui->preview->image.size();
    auto basis = type == "voxel" ? QString("xy") : plot["basis"].toString();
    int axis0 = QString("xyz").indexOf(basis[0]), axis1 = QString("xyz").indexOf(basis[1]);
    auto origin = plot["origin"].toArray(), width = plot["width"].toArray();
    auto coords = origin;
    coords[axis0] = origin.at(axis0).toDouble() + ((pixel.x()+0.5)/imageSize.width() - 0.5)*width.at(0).toDouble();
    coords[axis1] = origin.at(axis1).toDouble() + (0.5 - (pixel.y()+0.5)/imageSize.height())*width.at(1).toDouble();
    if (type == "voxel") {
        int nz = plot["pixels"].toArray().at(2).toInt();
        coords[2] = origin[2].toDouble() + ((nz/2+0.5)/nz-0.5)*width[2].toDouble();
    }
    auto color = ui->preview->image.pixelColor(pixel);
    QString domain = color == QColor("#ff00ff") ? uiText("几何重叠") : uiText("背景或空材料");
    auto legend = plot["legend"].toArray();
    int matches = 0;
    for (int i = 0; i < legend.size(); ++i) {
        auto row = legend.at(i).toObject();
        if (color != QColor(row["color"].toString())) continue;
        ++matches;
        domain = QString("%1 %2  %3").arg(plot["colorBy"].toString()).arg(row["id"].toInt()).arg(row["name"].toString());
        ui->table->selectRow(i);
    }
    if (matches > 1) domain = uiText("多个对象色值相同，请按图例核对");
    ui->probe->setText(QString(uiText("全局坐标 (%1) cm · %2")).arg(numbers(coords), domain));
}

void GeometryTasks::transferVolumes()
{
    if (ui->runIdentity.isEmpty() || ui->identity != ui->runIdentity || ui->result["domain"] != "cell") return;
    QJsonObject values;
    for (auto index : ui->table->selectionModel()->selectedRows()) {
        auto row = ui->table->item(index.row(), 0)->data(Qt::UserRole).toMap();
        int id = row.value("id").toInt();
        double volume = row.value("volumeCm3").toDouble();
        if (volume > 0 && ui->domains.value("cell").contains(id) && row.contains("stdDevCm3"))
            values[QString::number(id)] = QJsonObject{{"volumeCm3", volume}, {"stdDevCm3", row.value("stdDevCm3").toDouble()}};
    }
    if (values.isEmpty()) {
        QMessageBox::information(this, uiText("栅元体积"), uiText("所选对象中没有可写入的正体积工程栅元。"));
        return;
    }
    QString text = QString(uiText("将 %1 个栅元的有效体积和标准误差 (1σ，cm³) 写入中子学配置，用于通量和剂量归一化。")).arg(values.size());
    if (!ui->result["autoBounds"].toBool()) text += uiText("\n本次使用手动采样框，请确认它覆盖这些栅元在全局几何中的全部实例。");
    if (QMessageBox::question(this, uiText("采用随机体积"), text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
        emit volumesReady(values);
}
