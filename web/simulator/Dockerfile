# Simulador de trancas FR10 (MQTT). Le o TOML montado em /config/simulator.toml
# (ou o caminho em SIMULATOR_CONFIG). Python 3.12 traz tomllib na stdlib.
FROM python:3.12-slim

ENV PYTHONDONTWRITEBYTECODE=1 PYTHONUNBUFFERED=1
WORKDIR /app

COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt

COPY simulator.py .

# o TOML e montado como volume em runtime (nao embutido na imagem)
CMD ["python", "simulator.py"]
