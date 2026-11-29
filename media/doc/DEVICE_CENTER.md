# ReliefWin 驱动与设备中心

打开“设置 → 蓝牙和设备 → 驱动与设备中心”，或运行 `devicecenter.exe`。
“设置 → 系统 → 恢复”与开始菜单的管理工具中也有入口。

设备页提供已连接、存在问题、需要驱动和全部设备四种筛选，可以按名称、类别、提供商、设备实例和硬件 ID 搜索。
设备状态来自 Configuration Manager；禁用、断开连接和资源冲突不会被当作同一种“缺少驱动”。

## 安装、备份与还原

- 选择设备，再选择本地 INF。系统为该设备和本机架构建立兼容驱动列表，确认页显示提供商及版本。
- 操作仅安装到选中的设备。安装前重新读取设备状态，先备份现有驱动包，再将候选包交给 SetupAPI / NewDev 安装。
- 如果旧包无法完整备份，安装停止。没有旧驱动的新设备可以直接安装。
- 备份保存在 `%ProgramData%\ReliefWinDriverBackups`，包括驱动程序存储中相应包目录的全部文件。
  目录只允许管理员和 SYSTEM 写入，普通用户可以读取、导出。
- “历史与备份”显示各次操作及其结果；可选择旧记录还原。还原前同样备份当前驱动包。
- “导出备份”在所选目录中创建一个新子目录，不覆盖已有导出。使用导出的 INF 时，必须保留同目录中的附带文件。
- 需要重新启动时会明确提示，由用户决定重启时机。

仅支持独立存在于驱动程序存储中的驱动包。没有此类包的系统内置驱动不能导出。
启动必需、错误级别为严重或关键，以及无法读取保护状态的驱动，只允许查看或备份，不能在此界面中更新和还原。
提供商要求单独安装器、安装多个相互关联的驱动包或组件时，应使用提供商的安装程序。

每次修改先保存操作记录，再调用安装接口；日志替换采用临时文件、刷新和重命名。
中断或损坏的记录不会显示为成功。关闭窗口时等待正在执行的操作结束。
本应用的修改操作通过系统命名互斥量串行执行，并在实际安装前重读设备状态。
系统外部安装程序仍可能同时操作设备；应用会拒绝已检测到的状态变化，不声称提供跨程序的全局安装事务。

恢复中心按钮打开现有的离线驱动恢复页。离线恢复仍使用恢复中心已有的“禁用问题驱动／撤销禁用”，不将在线驱动安装接口用于离线系统。

## 接口依据和验证

设备枚举、兼容驱动选择、驱动程序存储位置和安装使用公开 Win32 接口，不新增 Windows ABI 或私有内核结构：

- [SetupDiGetClassDevsW](https://learn.microsoft.com/windows/win32/api/setupapi/nf-setupapi-setupdigetclassdevsw)
- [SetupDiBuildDriverInfoList](https://learn.microsoft.com/windows/win32/api/setupapi/nf-setupapi-setupdibuilddriverinfolist)
- [SetupGetInfDriverStoreLocationW](https://learn.microsoft.com/windows/win32/api/setupapi/nf-setupapi-setupgetinfdriverstorelocationw)
- [DiInstallDevice](https://learn.microsoft.com/windows/win32/api/newdev/nf-newdev-diinstalldevice)
- [CreateFileW](https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-createfilew)
- [MoveFileExW](https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-movefileexw)
- [InvalidateRect](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-invalidaterect)

构建 `devicecenter_test`，运行 `devicecenter_test.exe` 检查日志、包复制、失败清理和设备枚举。
在可丢弃的管理员测试环境运行 `devicecenter_test.exe /install`，额外创建独立的 ROOT 测试设备，验证安装、备份、导出、更新和还原；随后移除该测试设备和它产生的记录。
测试不替换真实硬件的驱动。真实设备绑定和运行仍需要相应硬件验证。
