import tkinter as tk
from tkinter import messagebox
import requests

api_key = '30d4741c779ba94c470ca1f63045390a'

class WeatherApp:
    def __init__(self, root):
        self.root = root
        self.root.title("Weather App")
        self.root.geometry("400x250")
        self.root.configure(bg="white")  
        self.create_widgets()   
      
    def create_widgets(self):
        # Add a frame for the input section
        self.input_frame = tk.Frame(self.root, bg="white",  relief="solid", borderwidth=1)
        self.input_frame.pack(pady=20, padx=10, fill="both")

        # Create and place the city input label and entry
        self.city_label = tk.Label(self.input_frame, text="Enter city:", font=("aerial", 12), bg="white")
        self.city_label.grid(row=0, column=0, padx=5, pady=5,sticky="w")

        self.city_entry = tk.Entry(self.input_frame, width=50, font=("aerial", 12))
        self.city_entry.grid(row=0, column=1, padx=5, pady=5)

        # Create and place the submit button
        self.submit_button = tk.Button(self.input_frame, text="Get Weather", command=self.on_submit, font=("Helvetica", 12), bg="white")
        self.submit_button.grid(row=1, columnspan=2, pady=10)

    def get_weather_data(self, city):
        try:
            response = requests.get(
                f"https://api.openweathermap.org/data/2.5/weather?q={city}&units=imperial&APPID={api_key}"
            )
            response.raise_for_status()
            return response.json()
        except requests.exceptions.HTTPError as http_err:
            messagebox.showerror("HTTP Error", f"HTTP error occurred: {http_err}")
        except requests.exceptions.RequestException as err:
            messagebox.showerror("Error", f"Error occurred: {err}")
        return None

    def display_weather(self, data, city):
        if data and data.get('cod') != '404':
            weather = data['weather'][0]['main']
            temp = round(data['main']['temp'])
            feels_like = round(data['main']['feels_like'])
            humidity = data['main']['humidity']
            wind_speed = round(data['wind']['speed'])

            weather_info = (
                f"Weather in {city}:\n"
                f"  Condition: {weather} \n"
                f"  Temperature: {temp}ºF (Feels like: {feels_like}ºF)\n"
                f"  Humidity: {humidity}%\n"
                f"  Wind Speed: {wind_speed} mph"
            )
            messagebox.showinfo("Weather Info", weather_info)
        else:
            messagebox.showerror("Error", "No City Found")

    def on_submit(self):
        city = self.city_entry.get()
        if city:
            weather_data = self.get_weather_data(city)
            self.display_weather(weather_data, city)
        else:
            messagebox.showerror("Input Error", "Please enter a city name")

if __name__ == "__main__":
    root = tk.Tk()
    app = WeatherApp(root)
    root.mainloop()