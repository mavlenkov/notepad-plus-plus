// Кириллица и эмодзи в одном документе 🌍
fn greeting(name: &str) -> String {
    format!("Привет, {name}!")
}

fn main() {
    let cities = ["Москва", "Казань", "Пермь"];

    for city in cities {
        println!("{}", greeting(city));
    }
}
