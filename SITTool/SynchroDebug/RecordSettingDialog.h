#pragma once

#include <QDialog>
#include <QString>

class QLineEdit;
class QCheckBox;
class QLabel;
class QTableWidget;
class SynchroDebugManagerUI;

/* D3：记录设置持久化（configs/SITTool.ini 的 [Record] 分组） */
QString recordSettingDefaultRootDir();
QString recordSettingRootDir();
void recordSettingSetRootDir(const QString &dir);
bool recordSettingAutoExportCsv();
void recordSettingSetAutoExportCsv(bool on);
/* R4：下发配置后自动开始记录（[Record] autoStartAfterDownload） */
bool recordSettingAutoStartAfterDownload();
void recordSettingSetAutoStartAfterDownload(bool on);

/* D3：数据记录设置对话框（记录根目录 / 停止后自动导出 CSV / 记录范围只读摘要 / 历史记录列表）。
   不带 Q_OBJECT，全部用 lambda 连接，避免 moc 登记。 */
class RecordSettingDialog : public QDialog
{
public:
	explicit RecordSettingDialog(SynchroDebugManagerUI *manager, QWidget *parent = nullptr);
	~RecordSettingDialog();

	/* R4：静态读取入口（与 recordRootDir()/autoExportCsv() 口径一致） */
	static bool autoStartAfterDownload() { return recordSettingAutoStartAfterDownload(); }
	static void setAutoStartAfterDownload(bool on) { recordSettingSetAutoStartAfterDownload(on); }

private:
	void refreshHistoryList();
	QString selectedRecordDir() const;
	void openDirectory(const QString &dir);
	void chooseRootDir();
	void restoreDefaultRootDir();
	void onExportCsv();
	void onLoadReplay();

	SynchroDebugManagerUI *mp_manager = nullptr;
	QLineEdit *mp_rootEdit = nullptr;
	QCheckBox *mp_autoExportCheck = nullptr;
	QLabel *mp_scopeLabel = nullptr;
	QTableWidget *mp_historyTable = nullptr;
};
