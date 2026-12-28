# Dew point

How far the air is from fog. Magnus's formula:

$$T_d = \frac{b\,\gamma}{a - \gamma}, \quad \gamma = \ln\frac{RH}{100} + \frac{a\,T}{b + T}$$

- [x] checked against the tables at 20 °C
- [ ] a warning on the display under 2 °C of spread

```python
import numpy as np
import matplotlib.pyplot as plt

def dew(t, rh, a=17.62, b=243.12):
    g = np.log(rh / 100) + a * t / (b + t)
    return b * g / (a - g)

rh = np.linspace(20, 100, 200)
plt.figure(figsize=(6.4, 1.7))
for t in (10, 20, 30):
    plt.plot(rh, dew(t, rh), label=f"{t} °C")
plt.ylabel("dew point (°C)")
plt.legend(ncols=3, loc="lower right")
plt.show()
```

```python
print(f"{dew(21.5, 52.5):.1f} °C")
```
