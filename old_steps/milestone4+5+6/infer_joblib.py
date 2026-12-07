import sys
import joblib
import numpy as np

model = joblib.load("modele_correspondance.joblib")
features = np.array([[float(x) for x in sys.argv[1:6]]])
prob = model.predict_proba(features)[0][1]
print(f"{prob:.6f}")