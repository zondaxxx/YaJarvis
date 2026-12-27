//! Прокси к локальному агенту Станции Макс (`alice-agent` на `127.0.0.1:8765`).
//! Переводит статус и действия управления железом, ТВ, LED и плеерами в защищённый API Джарвиса.

use super::reply;
use axum::{Json, extract::State, http::StatusCode, response::Response};
use serde_json::{Value, json};
use std::{sync::OnceLock, time::Duration};

const DEFAULT_AGENT_URL: &str = "http://127.0.0.1:8765";
const DEFAULT_TOKEN_FILE: &str = "/product/etc/alice-agent.token";

fn client() -> Option<&'static reqwest::Client> {
    static CLIENT: OnceLock<Option<reqwest::Client>> = OnceLock::new();
    CLIENT
        .get_or_init(|| {
            reqwest::Client::builder()
                .no_proxy()
                .timeout(Duration::from_secs(45))
                .build()
                .ok()
        })
        .as_ref()
}

fn agent_base_from(env_val: Option<String>) -> String {
    env_val
        .filter(|s| !s.trim().is_empty())
        .unwrap_or_else(|| DEFAULT_AGENT_URL.to_string())
        .trim_end_matches('/')
        .to_string()
}

fn read_token_from(path: &str) -> Result<String, String> {
    let raw = std::fs::read_to_string(path)
        .map_err(|_| "Локальный агент Станции Макс не настроен".to_string())?;
    let tok = raw.trim().to_string();
    if tok.is_empty() {
        return Err("Токен агента Станции Макс пуст".into());
    }
    Ok(tok)
}

fn config() -> Result<(String, String), String> {
    let base = agent_base_from(std::env::var("STATION_AGENT_URL").ok());
    let token_path = std::env::var("STATION_AGENT_TOKEN_FILE")
        .ok()
        .filter(|s| !s.trim().is_empty())
        .unwrap_or_else(|| DEFAULT_TOKEN_FILE.to_string());
    let token = read_token_from(&token_path)?;
    Ok((base, token))
}

async fn fetch_status_with(base: &str, token: &str) -> Result<Value, String> {
    let Some(c) = client() else {
        return Err("HTTP-клиент недоступен".into());
    };
    let resp = c
        .get(format!("{base}/api/status"))
        .header("X-Alice-Token", token)
        .timeout(Duration::from_secs(6))
        .send()
        .await
        .map_err(|e| format!("Агент Станции недоступен: {e}"))?;
    let status = resp.status();
    let mut val: Value = resp
        .json()
        .await
        .map_err(|e| format!("Некорректный ответ агента: {e}"))?;
    if !status.is_success() {
        let msg = val
            .get("error")
            .and_then(|v| v.as_str())
            .unwrap_or("Ошибка агента Станции");
        return Err(msg.to_string());
    }
    if let Some(obj) = val.as_object_mut() {
        obj.entry("available").or_insert(Value::Bool(true));
        obj.entry("online").or_insert(Value::Bool(true));
    }
    Ok(val)
}

async fn post_action_with(base: &str, token: &str, body: Value) -> (StatusCode, Value) {
    let Some(c) = client() else {
        return (
            StatusCode::SERVICE_UNAVAILABLE,
            json!({"ok": false, "error": "HTTP-клиент недоступен"}),
        );
    };
    let resp = match c
        .post(format!("{base}/api/action"))
        .header("X-Alice-Token", token)
        .json(&body)
        .send()
        .await
    {
        Ok(r) => r,
        Err(e) => {
            return (
                StatusCode::SERVICE_UNAVAILABLE,
                json!({"ok": false, "error": format!("Агент Станции недоступен: {e}")}),
            );
        }
    };
    let code = StatusCode::from_u16(resp.status().as_u16()).unwrap_or(StatusCode::BAD_GATEWAY);
    let val = resp
        .json::<Value>()
        .await
        .unwrap_or_else(|_| json!({"ok": code.is_success()}));
    (code, val)
}

/// Проверяет, доступен ли локальный агент Станции Макс на этом устройстве.
pub(crate) fn is_available() -> bool {
    config().is_ok()
}

/// Выполняет действие в `alice-agent` и возвращает человекочитаемое сообщение.
pub(crate) async fn call_action(body: Value) -> Result<String, String> {
    let (base, token) = config()?;
    let (code, val) = post_action_with(&base, &token, body).await;
    if code.is_success() {
        Ok(val
            .get("message")
            .and_then(|v| v.as_str())
            .unwrap_or("Выполнено")
            .to_string())
    } else {
        Err(val
            .get("error")
            .and_then(|v| v.as_str())
            .unwrap_or("Ошибка агента Станции")
            .to_string())
    }
}

/// Возвращает телеметрию Станции Макс. На других моделях без токена отвечает `available: false` без 500.
pub async fn status() -> Response {
    let Ok((base, token)) = config() else {
        return reply(
            StatusCode::OK,
            json!({
                "online": false,
                "available": false,
                "error": "Агент Станции Макс не обнаружен на этой колонке"
            }),
        );
    };
    match fetch_status_with(&base, &token).await {
        Ok(val) => reply(StatusCode::OK, val),
        Err(err) => reply(
            StatusCode::OK,
            json!({
                "online": false,
                "available": true,
                "error": err
            }),
        ),
    }
}

/// Передаёт действие управления в `alice-agent`.
pub async fn action(State(app): State<super::App>, Json(body): Json<Value>) -> Response {
    let (base, token) = match config() {
        Ok(cfg) => cfg,
        Err(err) => {
            return reply(
                StatusCode::SERVICE_UNAVAILABLE,
                json!({"ok": false, "error": err}),
            );
        }
    };
    let action_kind = body.get("action").and_then(Value::as_str);
    let op_kind = body.get("op").and_then(Value::as_str);
    let is_gaming = action_kind == Some("scene") && op_kind == Some("gaming");
    let is_pc_or_morning = action_kind == Some("scene") && matches!(op_kind, Some("pc_mode" | "morning"));
    let is_sleep = action_kind == Some("scene") && op_kind == Some("sleep");
    let (code, val) = if is_gaming {
        let ((code, val), _) = tokio::join!(
            post_action_with(&base, &token, body),
            crate::tools::enable_gaming_podsvetka(&app.plugins)
        );
        (code, val)
    } else if is_pc_or_morning {
        let ((code, val), _) = tokio::join!(
            post_action_with(&base, &token, body),
            crate::tools::set_room_lights(&app.plugins, true)
        );
        (code, val)
    } else if is_sleep {
        let ((code, val), _) = tokio::join!(
            post_action_with(&base, &token, body),
            crate::tools::set_room_lights(&app.plugins, false)
        );
        (code, val)
    } else {
        post_action_with(&base, &token, body).await
    };
    reply(code, val)
}

pub fn flash_matrix_banner(text: &str, ring_hex: &str, secs: u64) {
    if !is_available() {
        return;
    }
    let clean = text.replace(['\r', '\n', '\0'], " ");
    let clean = clean.trim();
    if clean.is_empty() {
        return;
    }
    let exp = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs().saturating_add(secs.clamp(1, 30)))
        .unwrap_or(0);
    if exp == 0 {
        return;
    }
    let hex = ring_hex.trim().trim_start_matches('#');
    let body = format!("{exp}\n{clean}\nring={hex}\n");
    let tmp = "/data/local/tmp/led-banner.txt.tmp";
    let dst = "/data/local/tmp/led-banner.txt";
    if std::fs::write(tmp, body).is_ok() {
        let _ = std::fs::rename(tmp, dst);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::{Router, extract::Request, routing::{get, post}};

    #[test]
    fn missing_token_returns_clear_error() {
        let missing = std::env::temp_dir().join("nonexistent-alice-agent-token-xyz");
        let _ = std::fs::remove_file(&missing);
        let err = read_token_from(missing.to_str().unwrap()).unwrap_err();
        assert!(err.contains("не настроен"));
    }

    #[tokio::test]
    async fn proxies_status_and_action_with_token_header() {
        let app = Router::new()
            .route(
                "/api/status",
                get(|req: Request| async move {
                    let ok_tok = req
                        .headers()
                        .get("x-alice-token")
                        .and_then(|v| v.to_str().ok())
                        == Some("secret-tok");
                    if !ok_tok {
                        return (StatusCode::UNAUTHORIZED, Json(json!({"error": "bad token"})));
                    }
                    (StatusCode::OK, Json(json!({"device": {"model": "Max"}})))
                }),
            )
            .route(
                "/api/action",
                post(|req: Request| async move {
                    let ok_tok = req
                        .headers()
                        .get("x-alice-token")
                        .and_then(|v| v.to_str().ok())
                        == Some("secret-tok");
                    if !ok_tok {
                        return (StatusCode::UNAUTHORIZED, Json(json!({"ok": false})));
                    }
                    (StatusCode::OK, Json(json!({"ok": true, "message": "Готово"})))
                }),
            );
        let listener = tokio::net::TcpListener::bind("127.0.0.1:0").await.unwrap();
        let addr = listener.local_addr().unwrap();
        let server = tokio::spawn(async move {
            let _ = axum::serve(listener, app).await;
        });

        let base = format!("http://{addr}");
        let st = fetch_status_with(&base, "secret-tok").await.unwrap();
        assert_eq!(st["online"], true);
        assert_eq!(st["available"], true);
        assert_eq!(st["device"]["model"], "Max");

        let (code, res) = post_action_with(&base, "secret-tok", json!({"action": "led", "op": "off"})).await;
        assert_eq!(code, StatusCode::OK);
        assert_eq!(res["ok"], true);
        assert_eq!(res["message"], "Готово");

        let (unauth_code, _) = post_action_with(&base, "wrong", json!({"action": "led", "op": "off"})).await;
        assert_eq!(unauth_code, StatusCode::UNAUTHORIZED);

        server.abort();
    }
}
