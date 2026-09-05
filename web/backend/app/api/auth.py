"""
Router de autenticacao e gestao de administradores.

  POST /auth/login       - OAuth2 password -> JWT
  GET  /auth/me          - dados do usuario logado
  POST /auth/password    - troca a propria senha
  GET  /auth/admins      - lista admins (multi-admin ready)
  POST /auth/admins      - cria admin (so owner/admin)

Reset de senha sem e-mail (codigos de recuperacao) entra numa proxima fase.
"""

from datetime import datetime, timezone

from fastapi import APIRouter, Depends, HTTPException, status
from fastapi.security import OAuth2PasswordRequestForm
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from app.db import get_session
from app.models import User
from app.schemas import AdminCreate, PasswordChange, Token, UserOut
from app.security import (
    create_access_token,
    get_current_user,
    get_user_by_username,
    hash_password,
    require_role,
    verify_password,
)

router = APIRouter(prefix="/auth", tags=["auth"])


@router.post("/login", response_model=Token)
async def login(
    form: OAuth2PasswordRequestForm = Depends(),
    session: AsyncSession = Depends(get_session),
):
    user = await get_user_by_username(session, form.username)
    if user is None or not verify_password(form.password, user.password_hash):
        # mensagem generica: nao revela se o usuario existe
        raise HTTPException(
            status_code=status.HTTP_401_UNAUTHORIZED,
            detail="Usuario ou senha invalidos",
            headers={"WWW-Authenticate": "Bearer"},
        )
    user.last_login_at = datetime.now(timezone.utc)
    await session.commit()
    return Token(access_token=create_access_token(str(user.id)))


@router.get("/me", response_model=UserOut)
async def me(user: User = Depends(get_current_user)):
    return user


@router.post("/password", status_code=status.HTTP_204_NO_CONTENT)
async def change_password(
    body: PasswordChange,
    user: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    if not verify_password(body.senha_atual, user.password_hash):
        raise HTTPException(
            status_code=status.HTTP_400_BAD_REQUEST, detail="Senha atual incorreta"
        )
    user.password_hash = hash_password(body.nova_senha)
    await session.commit()


@router.get("/admins", response_model=list[UserOut])
async def list_admins(
    _: User = Depends(require_role("owner", "admin")),
    session: AsyncSession = Depends(get_session),
):
    res = await session.execute(select(User).order_by(User.id))
    return list(res.scalars())


@router.post("/admins", response_model=UserOut, status_code=status.HTTP_201_CREATED)
async def create_admin(
    body: AdminCreate,
    _: User = Depends(require_role("owner", "admin")),
    session: AsyncSession = Depends(get_session),
):
    if await get_user_by_username(session, body.username) is not None:
        raise HTTPException(
            status_code=status.HTTP_409_CONFLICT, detail="Usuario ja existe"
        )
    user = User(
        username=body.username,
        password_hash=hash_password(body.password),
        role=body.role.value,
    )
    session.add(user)
    await session.commit()
    await session.refresh(user)
    return user
