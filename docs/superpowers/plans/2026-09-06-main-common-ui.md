# 统一 main 字体及公共入口

用户已明确要求所有 App 使用 main 字体体系，公共内容复用 main 的入口，避免新增接口。保留已验收的子 App 架构、业务、环形计时、额度页、纸艺天气与上滑返回。

- [x] 在真实 LVGL 截图前检查子 App 文本使用 main 角色字体和行距，先证明现有独立字体不满足要求。
- [x] 三 App 采用现有 ui_label/ui_button/ui_apply_font/ui_i18n_tag/ui_retranslate；动态文字在公共翻译后重绘。滚轮通过 ui_font_get 取得 main BODY 字体，沿用现有 LVGL 部件 API。
- [x] 移除 ui_app_font/ui_app_fonts_init、六份 Noto 字体、独立加载器和专用生成/打包工具；不引入替代字体接口。复用四个 main 角色：CAPTION=18、BODY=24、TITLE=36、MENU_TITLE=48。
- [x] 所有字库仍由等线、lv_font_conv、4bpp 普通 LVGL 格式生成；英文仍由 main 选择 Montserrat。为 2 MiB 槽只加入各角色实际需要的新增 App 字符，框架字符及原像素保持。无全局压缩字体、无载入字体堆分配。
- [x] 更新字体/视图回归，检查英文、中文、日文静态/动态文本、按钮、滚轮和语言切换；保留真实触摸、业务及资源生命周期测试。
- [x] 运行全套回归、两 profile 顺序构建及独立审查；app-only 烧录并请用户确认字体与公共控件。保留数据与分区，不自动再次合入 main。6473376 已烧录，用户确认「显示和操作均没问题」。
