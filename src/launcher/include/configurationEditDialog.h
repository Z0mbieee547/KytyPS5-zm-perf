#ifndef CONFIGURATION_EDIT_DIALOG_H
#define CONFIGURATION_EDIT_DIALOG_H

#include <QDialog>
#include <QString>
#include <QStringList>
class QByteArray;
class QCheckBox;
class QSpinBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMoveEvent;
class QResizeEvent;
class QToolButton;
class QSettings;
class QWidget;

class Configuration;
namespace Ui {
class ConfigurationEditDialog;
} // namespace Ui

class ConfigurationEditDialog: public QDialog {
	Q_OBJECT

public:
	explicit ConfigurationEditDialog(Configuration& info, QWidget* parent = nullptr);
	~ConfigurationEditDialog() override;

	static void WriteSettings(QSettings& s);
	static void ReadSettings(QSettings& s);

	void                      SetGlobalSettings(const QStringList& dirs);
	[[nodiscard]] QStringList GetGameDirectories() const;

signals:
	void PreviewControllerColor(const QString& color);

private:
	Ui::ConfigurationEditDialog* m_ui = nullptr;
	Configuration&               m_info;
	QGroupBox*                   m_game_dirs_group        = nullptr;
	QListWidget*                 m_game_dirs_list         = nullptr;
	QToolButton*                 m_remove_game_dir_button = nullptr;
	QGroupBox*                   m_dlss_group             = nullptr;
	QCheckBox*                   m_dlss_fg_check          = nullptr;
	QComboBox*                   m_dlss_mult_combo        = nullptr;
	QLineEdit*                   m_dlss_dir_edit          = nullptr;
	QLabel*                      m_dlss_status_label      = nullptr;
	QCheckBox*                   m_wave32_compute_check   = nullptr;
	QCheckBox*                   m_gpl_check              = nullptr;
	QCheckBox*                   m_fast_first_compute_check = nullptr;
	QCheckBox*                   m_ir_dom_loads_check       = nullptr;
	QCheckBox*                   m_zero_debug_check         = nullptr;
	QSpinBox*                    m_vram_budget_spin         = nullptr;
	QSpinBox*                    m_vram_headroom_spin       = nullptr;
	QSpinBox*                    m_ram_cache_spin           = nullptr;
	bool                         m_global_settings        = false;

protected:
	void Init(const Configuration& info);
	void InitGameDirectories();
	void InitDlssGroup();
	void UpdateDlssStatus();
	void AddGameDirectoryItem(const QString& dir);

	void moveEvent(QMoveEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;

	static QByteArray g_last_geometry;

	/*slots:*/

	void save();
	void clear();
	void add_game_directory();
	void remove_selected_game_directories();
	void update_game_directory_buttons();
};

#endif // CONFIGURATION_EDIT_DIALOG_H
