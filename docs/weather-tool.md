# 天气查询

2026-11-02：新增 `get_weather`，通过 WeatherAPI HTTPS 接口查询，不依赖外部 MCP 服务。

官方依据：[请求参数](https://www.weatherapi.com/docs/request-parameters/)、[实时天气](https://www.weatherapi.com/docs/realtime-api/)、[预报](https://www.weatherapi.com/docs/forecast-api/)、[错误码](https://www.weatherapi.com/docs/error-codes/)。

## 配置与使用

在 `tools.enabled` 中加入 `get_weather`，本地配置增加：

```json
"weather": {"api_key": "", "timeout_ms": 10000}
```

真实 Key 仅写入 Git 忽略的 `config/local.json`。缺少 Key 时不向模型提供工具；配置检查只显示是否已配置，不输出 Key。配置修改后重启 Web。

工具参数：`location` 为城市（建议加国家）或经纬度，`mode` 为 `current` 或 `forecast`；预报可选 `days` 为 1–3，默认 3。预报从查询地点的今天起算，返回明确日期。不知道地点时先询问用户，不使用 IP 自动定位。模型应核对返回地点，不把同名城市结果当作已确认位置。

返回当前温度、体感、天气描述、风速/风向、湿度、降水、UV 和更新时间；预报返回日期、最高/最低温、降雨概率、降水及最大风速。仅选取必要字段，不把逐小时原始数据全量送入上下文。数据提供方标为 WeatherAPI.com。

请求在共享 Asio executor 上异步执行，TLS 验证证书和主机名，总超时可配，响应体上限 512KiB。轮次取消后关闭请求，迟到结果不触发新回答。错误仅报告固定错误码，不记录请求 URL、Key 或供应商原始错误文本。

## 验证

`weather` 测试覆盖工具参数、能力过滤、取消和结果裁剪。`build/native/tests/weather_test config/local.json` 可直接通过同一 C++ HTTPS 实现查询上海三天预报，不调用大模型或触发播报。实际执行结果见开发实施指南追加记录。
