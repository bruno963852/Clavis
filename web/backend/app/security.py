"""
Seguranca: hash de senha (argon2), JWT (HS256) e dependencias de autenticacao.

O token carrega `sub` = id do usuario. get_current_user resolve o usuario a
partir do token; require_role restringe endpoints por papel (multi-admin ready).
"""

from datetime import datetime, timedelta, timezone

from fastapi import Depends, HTTPException, status
from fastapi.security import OAuth2PasswordBearer
from jose import JWTError, jwt
from passlib.context import CryptContext
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from app.config import get_settings
from app.db import get_session
from app.models import User

_pwd = CryptContext(schemes=["argon2"], deprecated="auto")
_settings = get_settings()

# tokenUrl e so para a doc do OpenAPI; o login real esta em /auth/login
oauth2_scheme = OAuth2PasswordBearer(tokenUrl="auth/login")


def hash_password(senha: str) -> str:
    return _pwd.hash(senha)


def verify_password(senha: str, hash_: str) -> bool:
    return _pwd.verify(senha, hash_)


def create_access_token(sub: str) -> str:
    expire = datetime.now(timezone.utc) + timedelta(
        minutes=_settings.access_token_expire_minutes
    )
    payload = {"sub": sub, "exp": expire}
    return jwt.encode(payload, _settings.jwt_secret, algorithm=_settings.jwt_algorithm)


async def get_current_user(
    token: str = Depends(oauth2_scheme),
    session: AsyncSession = Depends(get_session),
) -> User:
    cred_exc = HTTPException(
        status_code=status.HTTP_401_UNAUTHORIZED,
        detail="Credenciais invalidas",
        headers={"WWW-Authenticate": "Bearer"},
    )
    try:
        payload = jwt.decode(
            token, _settings.jwt_secret, algorithms=[_settings.jwt_algorithm]
        )
        user_id = payload.get("sub")
        if user_id is None:
            raise cred_exc
    except JWTError:
        raise cred_exc

    user = await session.get(User, int(user_id))
    if user is None:
        raise cred_exc
    return user


def require_role(*roles: str):
    """Dependencia que exige que o usuario tenha um dos papeis dados."""
    async def _dep(user: User = Depends(get_current_user)) -> User:
        if user.role not in roles:
            raise HTTPException(
                status_code=status.HTTP_403_FORBIDDEN, detail="Sem permissao"
            )
        return user
    return _dep


async def get_user_by_username(session: AsyncSession, username: str) -> User | None:
    res = await session.execute(select(User).where(User.username == username))
    return res.scalar_one_or_none()


def decode_subject(token: str) -> str | None:
    """Extrai o `sub` (id do usuario) de um JWT valido; None se invalido.
    Usado pelo WebSocket, que valida o token passado por query string."""
    try:
        payload = jwt.decode(
            token, _settings.jwt_secret, algorithms=[_settings.jwt_algorithm]
        )
        return payload.get("sub")
    except JWTError:
        return None
