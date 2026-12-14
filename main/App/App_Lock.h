#ifndef __APP_LOCK_H
#define __APP_LOCK_H

/**
 * @brief 门锁指令总路由处理入口
 * @note  外部调用者（如 App_Task）只需把读取到的完整的字符串交进来，
 *        本模块内部自动区分是特殊管理指令（00/01/10/11/99）还是普通开锁密码。
 * @param cmd 以 '\0' 结尾的输入字符串（不含 '#'）
 */
void App_Lock_CmdHandler(const char *cmd);

#endif