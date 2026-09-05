"""
WebSocket para o browser: empurra estado das trancas e eventos em tempo real.

O browser conecta em /ws?token=<JWT> (a WebSocket API do navegador nao manda
header Authorization, entao o token vai por query string e e validado aqui). O
canal e so de SAIDA (servidor -> browser); mensagens recebidas do cliente sao
ignoradas (servem de keepalive). A ponte MQTT (app.mqtt) chama manager.broadcast.
"""

from fastapi import APIRouter, Depends, Query, WebSocket, WebSocketDisconnect
from sqlalchemy.ext.asyncio import AsyncSession

from app.db import get_session
from app.models import User
from app.security import decode_subject

router = APIRouter()


class ConnectionManager:
    """Conjunto de conexoes ativas + broadcast JSON. Uma instancia global."""

    def __init__(self) -> None:
        self._active: set[WebSocket] = set()

    async def connect(self, ws: WebSocket) -> None:
        await ws.accept()
        self._active.add(ws)

    def disconnect(self, ws: WebSocket) -> None:
        self._active.discard(ws)

    async def broadcast(self, message: dict) -> None:
        # itera sobre copia: send pode falhar e remover a conexao
        for ws in list(self._active):
            try:
                await ws.send_json(message)
            except Exception:
                self.disconnect(ws)


manager = ConnectionManager()


@router.websocket("/ws")
async def ws_endpoint(
    ws: WebSocket,
    token: str = Query(...),
    session: AsyncSession = Depends(get_session),
):
    sub = decode_subject(token)
    user = await session.get(User, int(sub)) if sub is not None else None
    if user is None:
        await ws.close(code=1008)  # policy violation
        return

    await manager.connect(ws)
    try:
        while True:
            await ws.receive_text()  # keepalive; conteudo ignorado
    except WebSocketDisconnect:
        manager.disconnect(ws)
    except Exception:
        manager.disconnect(ws)
