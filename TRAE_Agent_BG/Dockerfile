FROM python:3.12-slim
COPY wheels /wheels
RUN pip install --no-index --find-links /wheels pg8000==1.31.2
WORKDIR /app
RUN pip install --no-deps --no-index --find-links /wheels numpy onnxruntime tokenizers redis
COPY search.py semantic.py guide.md ./
COPY models ./models
USER 65534
CMD ["python","-u","search.py"]
