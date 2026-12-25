FROM python:3.12-slim
WORKDIR /app
ENV PYTHONUNBUFFERED=1 PYTHONDONTWRITEBYTECODE=1
COPY requirements.txt .
RUN python -m pip install --no-cache-dir --disable-pip-version-check -r requirements.txt
COPY server.py gateway.py review.py trials.py progress.py ./
RUN chmod 0755 /app && chmod 0444 /app/server.py /app/gateway.py /app/review.py /app/trials.py /app/progress.py /app/requirements.txt \
    && mkdir /data /control && chown 10001:10001 /data /control
USER 10001:10001
RUN test -w /data
VOLUME ["/data"]
EXPOSE 8080/tcp
HEALTHCHECK --interval=30s --timeout=4s --start-period=10s --retries=3 CMD ["python","-c","import urllib.request; assert urllib.request.urlopen('http://127.0.0.1:8080/healthz',timeout=2).read().strip()==b'ok'"]
ENTRYPOINT ["python", "-B", "gateway.py", "--host", "0.0.0.0", "--port", "8080", "--db", "/data/profiles.sqlite3"]
