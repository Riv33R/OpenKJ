#include "dlgbookcreator.h"
#include "ui_dlgbookcreator.h"

#include <QDate>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QLocale>
#include <QMap>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QProgressDialog>
#include <QSet>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QUrl>
#include <algorithm>
#include <cmath>

namespace {

struct SongItem {
    QString title;
    QString songId;
};

struct ArtistGroup {
    QString artist;
    QString sectionLetter;
    QVector<SongItem> songs;
};

enum class RowKind {
    SectionLetter,
    ArtistHeader,
    SongRow
};

struct PlacedRow {
    RowKind kind{RowKind::SongRow};
    int col{0};
    int y{0};
    int height{0};
    QString text;
    QString songId;
    bool continued{false};
    bool zebraOdd{false};
};

struct LaidOutPage {
    QString firstArtist;
    QString lastArtist;
    QVector<PlacedRow> rows;
};

QString extractSectionLetter(const QString &artist) {
    const QString trimmed = artist.trimmed();
    if (trimmed.isEmpty())
        return QStringLiteral("#");
    const QChar ch = trimmed.at(0).toUpper();
    if (ch.isLetter())
        return QString(ch);
    return QStringLiteral("#");
}

int letterGroupOrder(const QString &letter) {
    if (letter == QLatin1String("#"))
        return 0;
    const ushort u = letter.at(0).unicode();
    // Cyrillic first for Russian karaoke catalogs, then Latin, then others
    if ((u >= 0x0400 && u <= 0x04FF))
        return 1;
    if ((u >= 'A' && u <= 'Z'))
        return 2;
    return 3;
}

} // namespace

DlgBookCreator::DlgBookCreator(QWidget *parent) :
        QDialog(parent),
        ui(new Ui::DlgBookCreator) {
    m_logger = spdlog::get("logger");
    ui->setupUi(this);
    loadSettings();
    setupConnections();
}

void DlgBookCreator::loadSettings() {
    m_settings.restoreWindowState(this);
    ui->cbxColumns->addItem("1", 1);
    ui->cbxColumns->addItem("2", 2);
    ui->cbxColumns->addItem("3", 3);
    ui->cbxPageSize->addItem(tr("Letter"), QPageSize::Letter);
    ui->cbxPageSize->addItem(tr("Legal"), QPageSize::Legal);
    ui->cbxPageSize->addItem(tr("A4"), QPageSize::A4);

    ui->fontCbxArtist->setCurrentFont(m_settings.bookCreatorArtistFont());
    ui->fontCbxTitle->setCurrentFont(m_settings.bookCreatorTitleFont());
    ui->fontCbxHeader->setCurrentFont(m_settings.bookCreatorHeaderFont());
    ui->fontCbxFooter->setCurrentFont(m_settings.bookCreatorFooterFont());
    ui->spinBoxSizeArtist->setValue(m_settings.bookCreatorArtistFont().pointSize());
    ui->spinBoxSizeTitle->setValue(m_settings.bookCreatorTitleFont().pointSize());
    ui->spinBoxSizeHeader->setValue(m_settings.bookCreatorHeaderFont().pointSize());
    ui->spinBoxSizeFooter->setValue(m_settings.bookCreatorFooterFont().pointSize());
    ui->checkBoxBoldArtist->setChecked(m_settings.bookCreatorArtistFont().bold());
    ui->checkBoxBoldTitle->setChecked(m_settings.bookCreatorTitleFont().bold());
    ui->checkBoxBoldHeader->setChecked(m_settings.bookCreatorHeaderFont().bold());
    ui->checkBoxBoldFooter->setChecked(m_settings.bookCreatorFooterFont().bold());
    ui->doubleSpinBoxLeft->setValue(m_settings.bookCreatorMarginLft());
    ui->doubleSpinBoxRight->setValue(m_settings.bookCreatorMarginRt());
    ui->doubleSpinBoxTop->setValue(m_settings.bookCreatorMarginTop());
    ui->doubleSpinBoxBottom->setValue(m_settings.bookCreatorMarginBtm());
    ui->cbxColumns->setCurrentIndex(std::clamp(m_settings.bookCreatorCols(), 0, 2));
    ui->cbxPageSize->setCurrentIndex(std::clamp(m_settings.bookCreatorPageSize(), 0, 2));
    ui->lineEditHeaderText->setText(m_settings.bookCreatorHeaderText());
    ui->lineEditFooterText->setText(m_settings.bookCreatorFooterText());
    ui->cbxPageNumbering->setChecked(m_settings.bookCreatorPageNumbering());
    ui->cbxCoverPage->setChecked(m_settings.bookCreatorCoverPage());
    ui->cbxShowSongId->setChecked(m_settings.bookCreatorShowSongId());
}

void DlgBookCreator::setupConnections() const {
    connect(ui->doubleSpinBoxLeft, qOverload<double>(&QDoubleSpinBox::valueChanged), &m_settings,
            &Settings::setBookCreatorMarginLft);
    connect(ui->doubleSpinBoxRight, qOverload<double>(&QDoubleSpinBox::valueChanged), &m_settings,
            &Settings::setBookCreatorMarginRt);
    connect(ui->doubleSpinBoxTop, qOverload<double>(&QDoubleSpinBox::valueChanged), &m_settings,
            &Settings::setBookCreatorMarginTop);
    connect(ui->doubleSpinBoxBottom, qOverload<double>(&QDoubleSpinBox::valueChanged), &m_settings,
            &Settings::setBookCreatorMarginBtm);
    connect(ui->fontCbxFooter, &QFontComboBox::currentFontChanged, this, &DlgBookCreator::saveFontSettings);
    connect(ui->spinBoxSizeFooter, qOverload<int>(&QSpinBox::valueChanged), this, &DlgBookCreator::saveFontSettings);
    connect(ui->checkBoxBoldFooter, qOverload<bool>(&QCheckBox::clicked), this, &DlgBookCreator::saveFontSettings);
    connect(ui->lineEditFooterText, &QLineEdit::textChanged, &m_settings, &Settings::setBookCreatorFooterText);
    connect(ui->fontCbxHeader, &QFontComboBox::currentFontChanged, this, &DlgBookCreator::saveFontSettings);
    connect(ui->spinBoxSizeHeader, qOverload<int>(&QSpinBox::valueChanged), this, &DlgBookCreator::saveFontSettings);
    connect(ui->checkBoxBoldHeader, qOverload<bool>(&QCheckBox::clicked), this, &DlgBookCreator::saveFontSettings);
    connect(ui->lineEditHeaderText, &QLineEdit::textChanged, &m_settings, &Settings::setBookCreatorHeaderText);
    connect(ui->fontCbxArtist, &QFontComboBox::currentFontChanged, this, &DlgBookCreator::saveFontSettings);
    connect(ui->spinBoxSizeArtist, qOverload<int>(&QSpinBox::valueChanged), this, &DlgBookCreator::saveFontSettings);
    connect(ui->checkBoxBoldArtist, qOverload<bool>(&QCheckBox::clicked), this, &DlgBookCreator::saveFontSettings);
    connect(ui->fontCbxTitle, &QFontComboBox::currentFontChanged, this, &DlgBookCreator::saveFontSettings);
    connect(ui->spinBoxSizeTitle, qOverload<int>(&QSpinBox::valueChanged), this, &DlgBookCreator::saveFontSettings);
    connect(ui->checkBoxBoldTitle, qOverload<bool>(&QCheckBox::clicked), this, &DlgBookCreator::saveFontSettings);
    connect(ui->cbxPageNumbering, qOverload<bool>(&QCheckBox::clicked), &m_settings,
            &Settings::setBookCreatorPageNumbering);
    connect(ui->cbxCoverPage, qOverload<bool>(&QCheckBox::clicked), &m_settings,
            &Settings::setBookCreatorCoverPage);
    connect(ui->cbxShowSongId, qOverload<bool>(&QCheckBox::clicked), &m_settings,
            &Settings::setBookCreatorShowSongId);
    connect(ui->buttonBox, &QDialogButtonBox::clicked, this, &DlgBookCreator::close);
    connect(ui->btnGenerate, &QPushButton::clicked, this, &DlgBookCreator::btnGenerateClicked);
    connect(ui->cbxColumns, qOverload<int>(&QComboBox::currentIndexChanged), &m_settings,
            &Settings::setBookCreatorCols);
    connect(ui->cbxPageSize, qOverload<int>(&QComboBox::currentIndexChanged), &m_settings,
            &Settings::setBookCreatorPageSize);
}

DlgBookCreator::~DlgBookCreator() = default;

void DlgBookCreator::saveFontSettings() {
    QFont tFont(ui->fontCbxTitle->currentFont());
    tFont.setPointSize(ui->spinBoxSizeTitle->value());
    tFont.setBold(ui->checkBoxBoldTitle->isChecked());
    m_settings.setBookCreatorTitleFont(tFont);

    QFont aFont(ui->fontCbxArtist->currentFont());
    aFont.setPointSize(ui->spinBoxSizeArtist->value());
    aFont.setBold(ui->checkBoxBoldArtist->isChecked());
    m_settings.setBookCreatorArtistFont(aFont);

    QFont hFont(ui->fontCbxHeader->currentFont());
    hFont.setPointSize(ui->spinBoxSizeHeader->value());
    hFont.setBold(ui->checkBoxBoldHeader->isChecked());
    m_settings.setBookCreatorHeaderFont(hFont);

    QFont fFont(ui->fontCbxFooter->currentFont());
    fFont.setPointSize(ui->spinBoxSizeFooter->value());
    fFont.setBold(ui->checkBoxBoldFooter->isChecked());
    m_settings.setBookCreatorFooterFont(fFont);
}

bool DlgBookCreator::generatePdf(const QString &filename, int nCols, bool interactive) {
    nCols = std::clamp(nCols, 1, 3);
    if (m_logger)
        m_logger->info("{} Beginning elegant PDF songbook generation: {}", m_loggingPrefix, filename.toStdString());

    std::unique_ptr<QProgressDialog> progress;
    if (interactive) {
        progress = std::make_unique<QProgressDialog>(this);
        progress->setWindowModality(Qt::WindowModal);
        progress->setCancelButton(nullptr);
        progress->setWindowTitle(tr("Создание PDF-каталога"));
        progress->setLabelText(tr("Чтение базы песен..."));
        progress->setRange(0, 0);
        progress->show();
        QApplication::processEvents();
    }

    // 1. Fetch all valid karaoke songs in a single fast SQL query
    QMap<QString, ArtistGroup> artistMap;
    QMap<QString, QSet<QString>> seenTitlesPerArtist;
    int totalSongs = 0;

    QSqlQuery query;
    query.exec("SELECT artist, title, discid FROM dbsongs "
               "WHERE discid != '!!BAD!!' AND discid != '!!DROPPED!!' "
               "ORDER BY artist COLLATE NOCASE, title COLLATE NOCASE");
    while (query.next()) {
        QString artist = query.value(0).toString().trimmed();
        QString title = query.value(1).toString().trimmed();
        QString songId = query.value(2).toString().trimmed();
        if (title.isEmpty() && artist.isEmpty())
            continue;
        if (artist.isEmpty())
            artist = tr("Разное");
        if (title.isEmpty())
            title = tr("Без названия");
        if (songId.compare("!!BAD!!", Qt::CaseInsensitive) == 0 ||
            songId.compare("!!DROPPED!!", Qt::CaseInsensitive) == 0) {
            songId.clear();
        }

        const QString artistKey = artist.toUpper();
        const QString dedupKey = title.toUpper();
        if (seenTitlesPerArtist[artistKey].contains(dedupKey))
            continue;
        seenTitlesPerArtist[artistKey].insert(dedupKey);

        auto it = artistMap.find(artistKey);
        if (it == artistMap.end()) {
            ArtistGroup grp;
            grp.artist = artist;
            grp.sectionLetter = extractSectionLetter(artist);
            it = artistMap.insert(artistKey, grp);
        }
        it->songs.push_back(SongItem{title, songId});
        totalSongs++;
    }

    QVector<ArtistGroup> groups;
    groups.reserve(artistMap.size());
    for (auto it = artistMap.cbegin(); it != artistMap.cend(); ++it)
        groups.push_back(it.value());

    std::sort(groups.begin(), groups.end(), [](const ArtistGroup &a, const ArtistGroup &b) {
        const int ga = letterGroupOrder(a.sectionLetter);
        const int gb = letterGroupOrder(b.sectionLetter);
        if (ga != gb)
            return ga < gb;
        const int lcmp = QString::localeAwareCompare(a.sectionLetter, b.sectionLetter);
        if (lcmp != 0)
            return lcmp < 0;
        return QString::localeAwareCompare(a.artist.toUpper(), b.artist.toUpper()) < 0;
    });
    for (auto &g : groups) {
        std::sort(g.songs.begin(), g.songs.end(), [](const SongItem &a, const SongItem &b) {
            return QString::localeAwareCompare(a.title.toUpper(), b.title.toUpper()) < 0;
        });
    }

    // 2. Configure QPdfWriter at 300 DPI for crisp vector typography & predictable geometry
    QPdfWriter pdf(filename);
    pdf.setResolution(300);
    const int pageSizeId = ui->cbxPageSize->currentData().isValid()
                           ? ui->cbxPageSize->currentData().toInt()
                           : static_cast<int>(QPageSize::A4);
    pdf.setPageSize(QPageSize(static_cast<QPageSize::PageSizeId>(pageSizeId)));
    pdf.setPageMargins(
            QMarginsF(ui->doubleSpinBoxLeft->value(), ui->doubleSpinBoxTop->value(),
                      ui->doubleSpinBoxRight->value(), ui->doubleSpinBoxBottom->value()),
            QPageLayout::Inch);

    QString headerTitle = ui->lineEditHeaderText->text().trimmed();
    if (headerTitle.isEmpty())
        headerTitle = tr("Каталог Караоке");
    pdf.setTitle(headerTitle);

    QPainter painter(&pdf);
    if (!painter.isActive()) {
        if (m_logger)
            m_logger->error("{} Failed to open PDF writer for {}", m_loggingPrefix, filename.toStdString());
        return false;
    }
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform, true);

    const int pageW = painter.viewport().width();
    const int pageH = painter.viewport().height();

    QFont aFont = m_settings.bookCreatorArtistFont();
    QFont tFont = m_settings.bookCreatorTitleFont();
    QFont hFont = m_settings.bookCreatorHeaderFont();
    QFont fFont = m_settings.bookCreatorFooterFont();

    QFont sectionFont = aFont;
    sectionFont.setPointSize(std::max(aFont.pointSize() + 3, 12));
    sectionFont.setBold(true);

    QFont idFont = tFont;
    idFont.setPointSize(std::max(tFont.pointSize() - 1, 7));
    idFont.setBold(true);

    const QFontMetrics fmArtist(aFont, &pdf);
    const QFontMetrics fmTitle(tFont, &pdf);
    const QFontMetrics fmHeader(hFont, &pdf);
    const QFontMetrics fmFooter(fFont, &pdf);
    const QFontMetrics fmSection(sectionFont, &pdf);
    const QFontMetrics fmId(idFont, &pdf);

    const bool includeCover = ui->cbxCoverPage->isChecked() && !groups.isEmpty();
    const bool showSongId = ui->cbxShowSongId->isChecked();
    const bool showPageNums = ui->cbxPageNumbering->isChecked();
    const QString footerText = ui->lineEditFooterText->text().trimmed();

    // Geometry constants (in 300 DPI device units: 300 units = 1 inch, ~11.8 units = 1 mm)
    const int headerBannerH = std::max(fmHeader.height() + 44, 118);
    const int headerGap = 32;
    const int contentTop = headerBannerH + headerGap;

    const bool hasFooter = !footerText.isEmpty() || showPageNums;
    const int footerAreaH = hasFooter ? std::max(fmFooter.height() + 40, 86) : 16;
    const int contentBottom = pageH - footerAreaH;

    const int colGutter = (nCols > 1) ? 42 : 0;
    const int colWidth = (pageW - colGutter * (nCols - 1)) / nCols;

    const int sectionH = std::max(fmSection.height() + 26, 72);
    const int sectionGapBefore = 18;
    const int sectionGapAfter = 10;

    const int artistH = std::max(fmArtist.height() + 20, 56);
    const int artistGapBefore = 12;
    const int artistGapAfter = 6;

    const int songH = std::max(fmTitle.height() + 12, 42);

    // 3. Pass 1: Compute exact multi-column pagination & section page numbers
    QVector<LaidOutPage> songPages;
    QVector<QPair<QString, int>> tocEntries; // (SectionLetter, 1-based PDF page number)
    QSet<QString> recordedLetters;

    if (groups.isEmpty()) {
        LaidOutPage emptyPage;
        songPages.push_back(emptyPage);
    } else {
        int curPageIdx = -1;
        int curCol = 0;
        int curY = contentTop;

        auto startNewPage = [&]() {
            songPages.push_back(LaidOutPage{});
            curPageIdx = songPages.size() - 1;
            curCol = 0;
            curY = contentTop;
        };

        auto advanceColumn = [&]() {
            curCol++;
            if (curCol >= nCols) {
                startNewPage();
            } else {
                curY = contentTop;
            }
        };

        auto registerArtistOnPage = [&](const QString &artistName) {
            auto &pg = songPages[curPageIdx];
            if (pg.firstArtist.isEmpty())
                pg.firstArtist = artistName;
            pg.lastArtist = artistName;
        };

        startNewPage();
        QString currentLetter;

        for (const ArtistGroup &grp : groups) {
            const bool needSection = (grp.sectionLetter != currentLetter);

            // Ensure section + artist + at least 1 song fit together at bottom of column
            if (needSection) {
                const int topPad = (curY > contentTop) ? sectionGapBefore : 0;
                const int minNeeded = topPad + sectionH + sectionGapAfter + artistH + artistGapAfter + songH;
                if (curY + minNeeded > contentBottom && curY > contentTop) {
                    advanceColumn();
                }
                if (curY > contentTop)
                    curY += sectionGapBefore;

                PlacedRow secRow;
                secRow.kind = RowKind::SectionLetter;
                secRow.col = curCol;
                secRow.y = curY;
                secRow.height = sectionH;
                secRow.text = grp.sectionLetter;
                songPages[curPageIdx].rows.push_back(secRow);

                currentLetter = grp.sectionLetter;
                if (!recordedLetters.contains(currentLetter)) {
                    recordedLetters.insert(currentLetter);
                    const int pdfPageNum = curPageIdx + 1 + (includeCover ? 1 : 0);
                    tocEntries.push_back(qMakePair(currentLetter, pdfPageNum));
                }
                curY += sectionH + sectionGapAfter;
            } else {
                const int topPad = (curY > contentTop) ? artistGapBefore : 0;
                const int minNeeded = topPad + artistH + artistGapAfter + songH;
                if (curY + minNeeded > contentBottom && curY > contentTop) {
                    advanceColumn();
                }
                if (curY > contentTop)
                    curY += artistGapBefore;
            }

            // Place Artist Header
            PlacedRow artRow;
            artRow.kind = RowKind::ArtistHeader;
            artRow.col = curCol;
            artRow.y = curY;
            artRow.height = artistH;
            artRow.text = grp.artist;
            artRow.continued = false;
            songPages[curPageIdx].rows.push_back(artRow);
            registerArtistOnPage(grp.artist);
            curY += artistH + artistGapAfter;

            // Place Songs
            for (int sIdx = 0; sIdx < grp.songs.size(); ++sIdx) {
                if (curY + songH > contentBottom && curY > contentTop) {
                    advanceColumn();
                    // Re-display artist header with "(продолж.)" at top of new column
                    PlacedRow contRow;
                    contRow.kind = RowKind::ArtistHeader;
                    contRow.col = curCol;
                    contRow.y = curY;
                    contRow.height = artistH;
                    contRow.text = grp.artist + tr(" (продолж.)");
                    contRow.continued = true;
                    songPages[curPageIdx].rows.push_back(contRow);
                    registerArtistOnPage(grp.artist);
                    curY += artistH + artistGapAfter;
                }

                PlacedRow sRow;
                sRow.kind = RowKind::SongRow;
                sRow.col = curCol;
                sRow.y = curY;
                sRow.height = songH;
                sRow.text = grp.songs.at(sIdx).title;
                sRow.songId = showSongId ? grp.songs.at(sIdx).songId : QString();
                sRow.zebraOdd = (sIdx % 2 == 1);
                songPages[curPageIdx].rows.push_back(sRow);
                curY += songH;
            }
        }
    }

    const int totalPdfPages = songPages.size() + (includeCover ? 1 : 0);
    const QString dateStr = QDate::currentDate().toString("dd.MM.yyyy");

    if (interactive && progress) {
        progress->setLabelText(tr("Отрисовка страниц PDF..."));
        progress->setRange(0, totalPdfPages);
        progress->setValue(0);
    }

    // Elegant Light Theme Palette
    const QColor cIndigoDark(30, 27, 75);     // #1E1B4B
    const QColor cIndigoMid(67, 56, 202);     // #4338CA
    const QColor cIndigoAccent(79, 70, 229);  // #4F46E5
    const QColor cCyanAccent(6, 182, 212);    // #06B6D4
    const QColor cSectionBg(238, 242, 255);   // #EEF2FF
    const QColor cSectionBorder(199, 210, 254);// #C7D2FE
    const QColor cArtistBg(241, 245, 249);    // #F1F5F9
    const QColor cZebraBg(248, 250, 252);     // #F8FAFC
    const QColor cTextPrimary(15, 23, 42);    // #0F172A
    const QColor cTextSong(30, 41, 59);       // #1E293B
    const QColor cTextMuted(100, 116, 139);   // #64748B
    const QColor cDivider(226, 232, 240);     // #E2E8F0

    int renderedPageNum = 0;

    // 4. Optional Cover Page with Statistics & Alphabetical Index
    if (includeCover) {
        renderedPageNum++;
        painter.fillRect(QRect(0, 0, pageW, pageH), Qt::white);

        // Hero Banner
        const int heroH = std::clamp(static_cast<int>(pageH * 0.28), 680, 980);
        QRectF heroRect(0, 0, pageW, heroH);
        QPainterPath heroPath;
        heroPath.addRoundedRect(heroRect, 36, 36);

        QLinearGradient heroGrad(0, 0, pageW, heroH);
        heroGrad.setColorAt(0.0, cIndigoDark);
        heroGrad.setColorAt(0.55, cIndigoMid);
        heroGrad.setColorAt(1.0, QColor(49, 46, 129));
        painter.setPen(Qt::NoPen);
        painter.setBrush(heroGrad);
        painter.drawPath(heroPath);

        // Subtle decorative circles inside hero banner
        painter.save();
        painter.setClipPath(heroPath);
        painter.setBrush(QColor(255, 255, 255, 16));
        painter.drawEllipse(QPointF(pageW * 0.88, heroH * 0.22), heroH * 0.55, heroH * 0.55);
        painter.setBrush(QColor(6, 182, 212, 28));
        painter.drawEllipse(QPointF(pageW * 0.10, heroH * 0.85), heroH * 0.42, heroH * 0.42);
        painter.restore();

        // Accent cyan-indigo stripe near bottom of hero
        QLinearGradient stripeGrad(pageW * 0.2, 0, pageW * 0.8, 0);
        stripeGrad.setColorAt(0.0, QColor(6, 182, 212, 0));
        stripeGrad.setColorAt(0.5, cCyanAccent);
        stripeGrad.setColorAt(1.0, QColor(99, 102, 241, 0));
        painter.setBrush(stripeGrad);
        painter.drawRoundedRect(QRectF(pageW * 0.18, heroH - 18, pageW * 0.64, 6), 3, 3);

        // Vector OpenKJ Microphone Logo
        int curHeroY = static_cast<int>(heroH * 0.11);
        QSvgRenderer logoRenderer(QStringLiteral(":icons/Icons/okjlogo.svg"));
        if (logoRenderer.isValid()) {
            const int logoSz = static_cast<int>(heroH * 0.26);
            QRectF logoCircle(pageW * 0.5 - logoSz * 0.58, curHeroY, logoSz * 1.16, logoSz * 1.16);
            painter.setBrush(QColor(255, 255, 255, 24));
            painter.setPen(QPen(QColor(103, 232, 249, 120), 3));
            painter.drawEllipse(logoCircle);
            QRectF logoRect(pageW * 0.5 - logoSz * 0.38, curHeroY + logoSz * 0.20, logoSz * 0.76, logoSz * 0.76);
            logoRenderer.render(&painter, logoRect);
            curHeroY += static_cast<int>(logoSz * 1.28);
        } else {
            curHeroY += static_cast<int>(heroH * 0.15);
        }

        // Cover Title & Subtitle
        QFont coverTitleFont = hFont;
        coverTitleFont.setPointSize(std::max(hFont.pointSize() + 12, 26));
        coverTitleFont.setBold(true);
        painter.setFont(coverTitleFont);
        painter.setPen(Qt::white);
        QFontMetrics fmCoverTitle(coverTitleFont, &pdf);
        const QString elidedCoverTitle = fmCoverTitle.elidedText(headerTitle.toUpper(), Qt::ElideRight, pageW - 140);
        painter.drawText(QRect(70, curHeroY, pageW - 140, fmCoverTitle.height() + 16),
                         Qt::AlignHCenter | Qt::AlignVCenter, elidedCoverTitle);
        curHeroY += fmCoverTitle.height() + 22;

        QFont coverSubFont = tFont;
        coverSubFont.setPointSize(std::max(tFont.pointSize() + 2, 11));
        coverSubFont.setBold(false);
        painter.setFont(coverSubFont);
        painter.setPen(QColor(199, 210, 254));
        painter.drawText(QRect(70, curHeroY, pageW - 140, QFontMetrics(coverSubFont, &pdf).height() + 10),
                         Qt::AlignHCenter | Qt::AlignVCenter,
                         tr("Каталог песен по исполнителям  •  Обновлено %1").arg(dateStr));

        // Statistics Cards Row
        int statsY = heroH + 54;
        const int statsH = 210;
        const int statGap = 44;
        const int statCardW = (pageW - statGap) / 2;

        auto drawStatCard = [&](int x, const QString &valueStr, const QString &labelStr, const QColor &accent) {
            QRectF r(x, statsY, statCardW, statsH);
            painter.setPen(QPen(cDivider, 3));
            painter.setBrush(cZebraBg);
            painter.drawRoundedRect(r, 24, 24);

            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawRoundedRect(QRectF(x + 28, statsY + 34, 10, statsH - 68), 5, 5);

            QFont numFont = hFont;
            numFont.setPointSize(22);
            numFont.setBold(true);
            painter.setFont(numFont);
            painter.setPen(accent);
            QFontMetrics fmNum(numFont, &pdf);
            painter.drawText(QRect(x + 64, statsY + 32, statCardW - 90, fmNum.height() + 8),
                             Qt::AlignLeft | Qt::AlignVCenter, valueStr);

            QFont lblFont = tFont;
            lblFont.setPointSize(10);
            lblFont.setBold(true);
            painter.setFont(lblFont);
            painter.setPen(cTextMuted);
            painter.drawText(QRect(x + 64, statsY + 38 + fmNum.height(), statCardW - 90, 56),
                             Qt::AlignLeft | Qt::AlignVCenter, labelStr);
        };

        const QLocale ruLoc(QLocale::Russian);
        drawStatCard(0, ruLoc.toString(groups.size()), tr("ИСПОЛНИТЕЛЕЙ В КАТАЛОГЕ"), cIndigoMid);
        drawStatCard(statCardW + statGap, ruLoc.toString(totalSongs), tr("ПЕСЕН ДОСТУПНО ДЛЯ ЗАКАЗА"), QColor(8, 145, 178));

        // Alphabetical Index Card
        int tocTop = statsY + statsH + 56;
        const int tocBottom = pageH - footerAreaH - 24;
        if (!tocEntries.isEmpty() && tocBottom - tocTop > 220) {
            QFont tocHdrFont = aFont;
            tocHdrFont.setPointSize(12);
            tocHdrFont.setBold(true);
            painter.setFont(tocHdrFont);
            painter.setPen(cTextPrimary);
            const int tocHdrH = QFontMetrics(tocHdrFont, &pdf).height() + 16;
            painter.drawText(QRect(8, tocTop, pageW - 16, tocHdrH),
                             Qt::AlignLeft | Qt::AlignVCenter, tr("АЛФАВИТНЫЙ УКАЗАТЕЛЬ"));
            tocTop += tocHdrH + 18;

            const int tocCols = (tocEntries.size() > 24) ? 4 : 3;
            const int tocRows = (tocEntries.size() + tocCols - 1) / tocCols;
            const int tocGapX = 28;
            const int tocGapY = 16;
            const int cellW = (pageW - tocGapX * (tocCols - 1)) / tocCols;
            const int availH = tocBottom - tocTop;
            const int cellH = std::clamp((availH - tocGapY * std::max(0, tocRows - 1)) / std::max(1, tocRows), 52, 86);

            QFont tocLetterFont = aFont;
            tocLetterFont.setPointSize(10);
            tocLetterFont.setBold(true);
            QFont tocPageFont = tFont;
            tocPageFont.setPointSize(9);
            tocPageFont.setBold(true);

            for (int idx = 0; idx < tocEntries.size(); ++idx) {
                const int r = idx % tocRows;
                const int c = idx / tocRows;
                const int cx = c * (cellW + tocGapX);
                const int cy = tocTop + r * (cellH + tocGapY);
                if (cy + cellH > tocBottom)
                    continue;

                QRectF tileRect(cx, cy, cellW, cellH);
                painter.setPen(QPen(cDivider, 2));
                painter.setBrush(Qt::white);
                painter.drawRoundedRect(tileRect, 14, 14);

                const int badgeSz = cellH - 18;
                QRectF badgeRect(cx + 10, cy + 9, badgeSz, badgeSz);
                painter.setPen(Qt::NoPen);
                painter.setBrush(cSectionBg);
                painter.drawRoundedRect(badgeRect, 10, 10);

                painter.setFont(tocLetterFont);
                painter.setPen(cIndigoMid);
                painter.drawText(badgeRect.toRect(), Qt::AlignCenter, tocEntries.at(idx).first);

                painter.setFont(tocPageFont);
                painter.setPen(cTextMuted);
                const QString pgLabel = tr("стр. %1").arg(tocEntries.at(idx).second);
                painter.drawText(QRect(cx + badgeSz + 22, cy, cellW - badgeSz - 36, cellH),
                                 Qt::AlignRight | Qt::AlignVCenter, pgLabel);
            }
        }

        // Cover Footer
        if (hasFooter) {
            const int fy = pageH - footerAreaH + 14;
            painter.setPen(QPen(cDivider, 2));
            painter.drawLine(0, fy, pageW, fy);
            painter.setFont(fFont);
            painter.setPen(cTextMuted);
            const QString leftFooter = footerText.isEmpty() ? headerTitle : footerText;
            painter.drawText(QRect(0, fy + 10, pageW / 2, footerAreaH - 14),
                             Qt::AlignLeft | Qt::AlignVCenter, leftFooter);
            if (showPageNums) {
                painter.drawText(QRect(pageW / 2, fy + 10, pageW / 2, footerAreaH - 14),
                                 Qt::AlignRight | Qt::AlignVCenter,
                                 tr("Стр. 1 из %1").arg(totalPdfPages));
            }
        }

        if (interactive && progress) {
            progress->setValue(renderedPageNum);
            QApplication::processEvents();
        }

        pdf.newPage();
    }

    // 5. Pass 2: Render Songbook Pages
    for (int pIdx = 0; pIdx < songPages.size(); ++pIdx) {
        if (pIdx > 0)
            pdf.newPage();

        renderedPageNum++;
        const LaidOutPage &pg = songPages.at(pIdx);

        painter.fillRect(QRect(0, 0, pageW, pageH), Qt::white);

        // Top Page Banner
        QRectF hdrRect(0, 0, pageW, headerBannerH);
        QPainterPath hdrPath;
        hdrPath.addRoundedRect(hdrRect, 20, 20);
        QLinearGradient hdrGrad(0, 0, pageW, 0);
        hdrGrad.setColorAt(0.0, cIndigoDark);
        hdrGrad.setColorAt(1.0, cIndigoMid);
        painter.setPen(Qt::NoPen);
        painter.setBrush(hdrGrad);
        painter.drawPath(hdrPath);

        // Thin cyan accent line at bottom of banner
        painter.setBrush(cCyanAccent);
        painter.drawRoundedRect(QRectF(24, headerBannerH - 6, pageW - 48, 4), 2, 2);

        // Range Pill on Right of Header ("БАСТА — КИНО")
        int rangePillW = 0;
        if (!pg.firstArtist.isEmpty()) {
            QString rangeText = pg.firstArtist.toUpper();
            if (!pg.lastArtist.isEmpty() && pg.lastArtist.compare(pg.firstArtist, Qt::CaseInsensitive) != 0)
                rangeText += QStringLiteral("  —  ") + pg.lastArtist.toUpper();

            QFont rangeFont = tFont;
            rangeFont.setPointSize(std::max(tFont.pointSize(), 9));
            rangeFont.setBold(true);
            QFontMetrics fmRange(rangeFont, &pdf);
            rangeText = fmRange.elidedText(rangeText, Qt::ElideRight, pageW / 2 - 60);
            rangePillW = fmRange.horizontalAdvance(rangeText) + 48;
            const int pillH = std::min(headerBannerH - 34, fmRange.height() + 20);
            QRectF pillRect(pageW - rangePillW - 28, (headerBannerH - pillH) * 0.5, rangePillW, pillH);
            painter.setBrush(QColor(255, 255, 255, 32));
            painter.setPen(QPen(QColor(255, 255, 255, 70), 2));
            painter.drawRoundedRect(pillRect, pillH * 0.5, pillH * 0.5);

            painter.setFont(rangeFont);
            painter.setPen(Qt::white);
            painter.drawText(pillRect.toRect(), Qt::AlignCenter, rangeText);
        }

        // Header Title on Left
        painter.setFont(hFont);
        painter.setPen(Qt::white);
        const int maxHdrTitleW = pageW - rangePillW - 96;
        const QString elidedHdr = fmHeader.elidedText(headerTitle, Qt::ElideRight, std::max(200, maxHdrTitleW));
        painter.drawText(QRect(32, 0, std::max(200, maxHdrTitleW), headerBannerH - 4),
                         Qt::AlignLeft | Qt::AlignVCenter, elidedHdr);

        // Subtle Column Gutter Hairlines
        if (nCols > 1 && !pg.rows.isEmpty()) {
            painter.setPen(QPen(cDivider, 2));
            for (int c = 1; c < nCols; ++c) {
                const int gx = c * colWidth + (c - 1) * colGutter + colGutter / 2;
                painter.drawLine(gx, contentTop, gx, contentBottom - 8);
            }
        }

        // Empty Database Placeholder
        if (groups.isEmpty()) {
            painter.setFont(aFont);
            painter.setPen(cTextMuted);
            painter.drawText(QRect(0, contentTop, pageW, contentBottom - contentTop),
                             Qt::AlignCenter, tr("В базе караоке пока нет песен"));
        }

        // Render Placed Rows
        for (const PlacedRow &row : pg.rows) {
            const int colX = row.col * (colWidth + colGutter);

            if (row.kind == RowKind::SectionLetter) {
                QRectF barRect(colX, row.y, colWidth, row.height);
                painter.setPen(Qt::NoPen);
                painter.setBrush(cSectionBg);
                painter.drawRoundedRect(barRect, 14, 14);

                painter.setPen(QPen(cSectionBorder, 3));
                painter.drawLine(colX + 12, row.y + row.height - 2, colX + colWidth - 12, row.y + row.height - 2);

                const int badgeW = std::max(row.height + 6, fmSection.horizontalAdvance(row.text) + 32);
                QRectF badgeRect(colX + 10, row.y + 8, badgeW, row.height - 16);
                painter.setPen(Qt::NoPen);
                painter.setBrush(cIndigoMid);
                painter.drawRoundedRect(badgeRect, 10, 10);

                painter.setFont(sectionFont);
                painter.setPen(Qt::white);
                painter.drawText(badgeRect.toRect(), Qt::AlignCenter, row.text);

            } else if (row.kind == RowKind::ArtistHeader) {
                QRectF cardRect(colX, row.y, colWidth, row.height);
                painter.setPen(Qt::NoPen);
                painter.setBrush(cArtistBg);
                painter.drawRoundedRect(cardRect, 10, 10);

                painter.setBrush(row.continued ? QColor(148, 163, 184) : cIndigoAccent);
                painter.drawRoundedRect(QRectF(colX, row.y + 6, 10, row.height - 12), 4, 4);

                painter.setFont(aFont);
                painter.setPen(row.continued ? cTextMuted : cTextPrimary);
                const int textX = colX + 24;
                const int textW = colWidth - 36;
                const QString elidedArtist = fmArtist.elidedText(row.text, Qt::ElideRight, textW);
                painter.drawText(QRect(textX, row.y, textW, row.height),
                                 Qt::AlignLeft | Qt::AlignVCenter, elidedArtist);

            } else if (row.kind == RowKind::SongRow) {
                if (row.zebraOdd) {
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(cZebraBg);
                    painter.drawRoundedRect(QRectF(colX + 6, row.y, colWidth - 12, row.height), 6, 6);
                }

                // SongID pill on the right (if non-empty)
                int idReservedW = 0;
                if (!row.songId.isEmpty()) {
                    const QString cleanId = fmId.elidedText(row.songId, Qt::ElideRight, colWidth / 3);
                    const int pillW = fmId.horizontalAdvance(cleanId) + 24;
                    const int pillH = std::min(row.height - 8, fmId.height() + 8);
                    QRectF idRect(colX + colWidth - pillW - 12, row.y + (row.height - pillH) * 0.5, pillW, pillH);
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(cSectionBg);
                    painter.drawRoundedRect(idRect, 6, 6);

                    painter.setFont(idFont);
                    painter.setPen(cIndigoMid);
                    painter.drawText(idRect.toRect(), Qt::AlignCenter, cleanId);
                    idReservedW = pillW + 20;
                }

                // Musical bullet
                painter.setFont(tFont);
                painter.setPen(cIndigoAccent);
                painter.drawText(QRect(colX + 18, row.y, 26, row.height),
                                 Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("♪"));

                // Song Title cleanly elided to column width
                painter.setPen(cTextSong);
                const int titleX = colX + 46;
                const int titleW = std::max(40, colWidth - 58 - idReservedW);
                const QString elidedTitle = fmTitle.elidedText(row.text, Qt::ElideRight, titleW);
                painter.drawText(QRect(titleX, row.y, titleW, row.height),
                                 Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);
            }
        }

        // Bottom Footer
        if (hasFooter) {
            const int fy = pageH - footerAreaH + 14;
            painter.setPen(QPen(cDivider, 2));
            painter.drawLine(0, fy, pageW, fy);

            int pageBadgeW = 0;
            if (showPageNums) {
                const QString pageStr = tr("Стр. %1 из %2").arg(renderedPageNum).arg(totalPdfPages);
                QFont pgFont = fFont;
                pgFont.setBold(true);
                QFontMetrics fmPg(pgFont, &pdf);
                pageBadgeW = fmPg.horizontalAdvance(pageStr) + 36;
                const int badgeH = std::min(footerAreaH - 22, fmPg.height() + 14);
                QRectF pgRect(pageW - pageBadgeW, fy + (footerAreaH - 14 - badgeH) * 0.5 + 4, pageBadgeW, badgeH);
                painter.setPen(Qt::NoPen);
                painter.setBrush(cSectionBg);
                painter.drawRoundedRect(pgRect, badgeH * 0.5, badgeH * 0.5);

                painter.setFont(pgFont);
                painter.setPen(cIndigoMid);
                painter.drawText(pgRect.toRect(), Qt::AlignCenter, pageStr);
            }

            if (!footerText.isEmpty()) {
                painter.setFont(fFont);
                painter.setPen(cTextMuted);
                const int availFooterW = std::max(100, pageW - pageBadgeW - 32);
                const QString elidedFooter = fmFooter.elidedText(footerText, Qt::ElideRight, availFooterW);
                painter.drawText(QRect(0, fy + 8, availFooterW, footerAreaH - 14),
                                 Qt::AlignLeft | Qt::AlignVCenter, elidedFooter);
            }
        }

        if (interactive && progress) {
            progress->setValue(renderedPageNum);
            QApplication::processEvents();
        }
    }

    painter.end();
    if (progress)
        progress->close();

    if (m_logger)
        m_logger->info("{} Songbook PDF generation complete ({} pages, {} songs)",
                       m_loggingPrefix, totalPdfPages, totalSongs);

    if (interactive) {
        const auto ans = QMessageBox::question(
                this,
                tr("Каталог готов"),
                tr("PDF-каталог успешно создан (%1 стр., %2 песен).\nОткрыть готовый файл?")
                        .arg(totalPdfPages)
                        .arg(totalSongs),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::Yes);
        if (ans == QMessageBox::Yes) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(filename));
        }
    }
    return true;
}

void DlgBookCreator::btnGenerateClicked() {
    saveFontSettings();
    QString defFn = "Karaoke_Catalog.pdf";
#ifdef Q_OS_LINUX
    QString defaultFilePath =
            QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QDir::separator() + defFn;
    QString saveFilePath = QFileDialog::getSaveFileName(this, tr("Сохранить PDF-каталог"), defaultFilePath,
                                                        tr("PDF файлы (*.pdf)"), nullptr, QFileDialog::DontUseNativeDialog);
#else
    QString defaultFilePath =
            QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QDir::separator() + defFn;
    QString saveFilePath = QFileDialog::getSaveFileName(this, tr("Сохранить PDF-каталог"), defaultFilePath,
                                                        tr("PDF файлы (*.pdf)"), nullptr);
#endif
    if (!saveFilePath.isEmpty()) {
        QApplication::processEvents();
        generatePdf(saveFilePath, ui->cbxColumns->currentData().toInt(), true);
    }
}

void DlgBookCreator::resizeEvent(QResizeEvent *event) {
    m_settings.saveWindowState(this);
    QDialog::resizeEvent(event);
}
