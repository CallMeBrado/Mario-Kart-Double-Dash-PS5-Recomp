FROM python:3.12-slim
WORKDIR /app
COPY server.py .
RUN mkdir /data && chown 10001:10001 /data
USER 10001:10001
RUN test -w /data
VOLUME ["/data"]
EXPOSE 31942/tcp
ENTRYPOINT ["python", "-B", "server.py", "--host", "0.0.0.0", "--db", "/data/profiles.sqlite3"]
