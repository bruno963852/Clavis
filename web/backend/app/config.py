"""
Configuracao da aplicacao (pydantic-settings).

Le variaveis de ambiente / .env. Em desenvolvimento, o DATABASE_URL cai para
SQLite (aiosqlite) para rodar sem Postgres; no docker-compose ele e sobreposto
para Postgres (asyncpg). Nunca colocar segredo no codigo - tudo vem do ambiente.
"""

from functools import lru_cache

from pydantic_settings import BaseSettings, SettingsConfigDict


class Settings(BaseSettings):
    model_config = SettingsConfigDict(env_file=".env", extra="ignore")

    # Banco: default SQLite para dev; docker sobrepoe com Postgres/asyncpg.
    database_url: str = "sqlite+aiosqlite:///./clavis-dev.db"

    # Auth admin (JWT)
    jwt_secret: str = "dev-inseguro-troque-no-.env"
    jwt_algorithm: str = "HS256"
    access_token_expire_minutes: int = 60

    # Admin inicial (semeado no 1o boot se a tabela estiver vazia)
    admin_username: str = "admin"
    admin_password: str = "admin"

    # Ponte MQTT (fase 3). O backend conecta como conta de servico (nao como
    # device). Vazio = sem auth (broker de dev). reconnect = espera entre
    # tentativas quando o broker esta indisponivel.
    mqtt_host: str = "localhost"
    mqtt_port: int = 1883
    mqtt_username: str = ""
    mqtt_password: str = ""
    mqtt_reconnect_seconds: int = 5
    mqtt_base_topic: str = "tranca"

    # Token compartilhado que o EMQX injeta (header X-Hook-Token) ao chamar os
    # hooks de auth/ACL de device (/internal/mqtt/*). Fail-closed: se vazio, os
    # hooks NEGAM tudo (evita expor o broker por esquecimento). Em dev puro (sem
    # broker) nada chama esses hooks, entao deixar vazio nao atrapalha.
    mqtt_hook_token: str = ""

    # CORS (front em dev: Vite em 5173). Lista separada por virgula.
    cors_origins: str = "http://localhost:5173,http://127.0.0.1:5173"

    @property
    def cors_origins_list(self) -> list[str]:
        return [o.strip() for o in self.cors_origins.split(",") if o.strip()]


@lru_cache
def get_settings() -> Settings:
    return Settings()
