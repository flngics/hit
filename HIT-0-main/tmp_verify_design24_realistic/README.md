# Realistic-Time Verification Suite

本目录是 HIS 控制台系统的真实时间端到端联测套件。它按当前控制台交互录入 input，并对输出文本、保存文件、审计日志和导入结果做断言。

## 运行方式

```powershell
powershell -ExecutionPolicy Bypass -File tmp_verify_design24_realistic/run_realistic_suite.ps1
```

如果需要指定 MinGW：

```powershell
$env:PATH='E:/mingw64/bin;' + $env:PATH
powershell -ExecutionPolicy Bypass -File tmp_verify_design24_realistic/run_realistic_suite.ps1
```

## 当前规模

套件当前包含 19 个 case：

- `auth_admin_login`
- `audit_log_operations`
- `patient_portal_and_auth_negative`
- `registration_consultation_exam`
- `immediate_validation_negative`
- `registration_past_date_rejected`
- `emergency_priority_queue`
- `prescription_dispense_stockin`
- `prescription_price_lock`
- `low_stock_alert`
- `inpatient_admit_discharge`
- `import_records`
- `import_invalid_rows_matrix`
- `modify_delete_records`
- `reports_release`
- `report_full_menu_coverage`
- `patient_history_query`
- `save_load`
- `save_load_integrity_strong`

最近一次验证结果：`PASS=19 FAIL=0`。

## 输入约定

普通门诊挂号已经改为按号源序号选择：

```text
患者ID
0
科室编码
挂号日期
号源序号
```

不要再在普通门诊创建或修改输入中插入医生 ID 和小时段起始小时，否则后续菜单会串位。

创建就诊已经改为按候诊队列序号选择：

```text
医生ID过滤（管理员可选，医生账号省略）
候诊队列序号
主诉
诊断
医嘱
```

药房发药已经改为按待发药列表序号选择：

```text
待发药处方序号
```

## 输出断言约定

- 报表表头使用中文，例如 `医生 | 科室 | 挂号数`。
- 患者、医生优先断言“姓名（ID）”，例如 `蒋鑫涛（P000001）`、`李建国（NK001）`。
- 费用清单断言中文项目名，例如 `挂号费`、`检查费`、`药品费`、`住院费用`。
- 尽量不要断言完整动态 ID；确实稳定的历史 seed ID 可以保留。
- 普通门诊新增/修改挂号主路径使用 `2026-05-10`，避免触发过去日期限制。

## 文件输出

- 汇总结果：`tmp_verify_design24_realistic/summary.json`
- seed 校验报告：`tmp_verify_design24_realistic/seed_validation_report.json`
- case 工作目录：`tmp_verify_design24_realistic/.run/<case-id>/`
- case 输出：`.run/<case-id>/output.txt`
- case 运行时数据快照：`.run/<case-id>/data/runtime/*.txt`

## 新增 case 建议

新增 case 时优先遵守以下原则：

- 普通门诊通过“科室 + 日期 + 号源序号”驱动。
- 就诊通过“候诊队列序号”驱动。
- 发药通过“待发药处方序号”驱动。
- 报表断言跟随中文化输出。
- 如果是负向输入校验，配套写 `assert_not_contains.txt`，确保流程没有继续询问后续字段。
