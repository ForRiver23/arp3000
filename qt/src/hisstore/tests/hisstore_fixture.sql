-- 合成测试数据：历史存储登记。站、间隔、设备和遥测名都是测试名，不是现场数据。
-- 点 1 是有效遥测；点 2 的断面在自检里一直是无效品质，用来核对无效品质不进统计。
-- 存储周期 5 分钟，一天 288 个时段。每行一条语句，语句内不含分号。
INSERT INTO "HTDAYSTORE" ("ID", "SIGTYPE", "SIGID", "SIGNAME", "STOREMODE", "STOREPERIOD", "SITENAME", "BAYNAME", "EQUIPNAME") VALUES (1, 1, 1, '测试遥测1', 1, 5, '测试站', '测试间隔1', '测试设备1');
INSERT INTO "HTDAYSTORE" ("ID", "SIGTYPE", "SIGID", "SIGNAME", "STOREMODE", "STOREPERIOD", "SITENAME", "BAYNAME", "EQUIPNAME") VALUES (2, 1, 2, '测试遥测2', 1, 5, '测试站', '测试间隔1', '测试设备1');
INSERT INTO "HTDAYSTORE" ("ID", "SIGTYPE", "SIGID", "SIGNAME", "STOREMODE", "STOREPERIOD", "SITENAME", "BAYNAME", "EQUIPNAME") VALUES (3, 1, 1, '测试遥测1秒级', 2, 1, '测试站', '测试间隔1', '测试设备1');
INSERT INTO "HTDAYSTORE" ("ID", "SIGTYPE", "SIGID", "SIGNAME", "STOREMODE", "STOREPERIOD", "SITENAME", "BAYNAME", "EQUIPNAME") VALUES (4, 3, 1, '测试遥脉1', 1, 5, '测试站', '测试间隔1', '测试设备1');
