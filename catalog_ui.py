"""Tag browser and local installation settings for Nain Launcher."""
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

import packages as pkg


class Catalog(ttk.Frame):
    def __init__(self, root):
        super().__init__(root, padding=16)
        self.pack(fill="both", expand=True)
        self.columnconfigure(0, weight=1)
        self.rowconfigure(5, weight=1)
        self.messages = queue.Queue()
        self.tags = {}
        self.product = tk.StringVar(value="nane")
        self.tag = tk.StringVar()
        self.status = tk.StringVar(value="Choose Refresh tags to browse GitHub.")
        self.choices = {c: tk.BooleanVar(value=c == "Release") for c in pkg.CONFIGS}
        select = ttk.Frame(self)
        select.grid(row=0, column=0, sticky="ew")
        self.selector = ttk.Combobox(select, state="readonly", textvariable=self.product, values=list(pkg.PRODUCTS))
        self.selector.pack(side="left")
        self.selector.bind("<<ComboboxSelected>>", lambda _: self.changed())
        self.refresh = ttk.Button(select, text="Refresh tags", command=self.fetch)
        self.refresh.pack(side="left", padx=8)
        self.tagbox = ttk.Combobox(self, state="readonly", textvariable=self.tag)
        self.tagbox.grid(row=1, column=0, sticky="ew", pady=(10, 2))
        self.checks = ttk.Frame(self)
        self.checks.grid(row=2, column=0, sticky="w")
        for cfg, value in self.choices.items():
            ttk.Checkbutton(self.checks, text=cfg, variable=value).pack(side="left", padx=(0, 8))
        actions = ttk.Frame(self)
        actions.grid(row=3, column=0, sticky="w", pady=8)
        self.install = ttk.Button(actions, text="Install selected tag", command=self.start_install)
        self.install.pack(side="left")
        ttk.Button(actions, text="Attach local bin…", command=self.attach).pack(side="left", padx=8)
        ttk.Label(self, text="Installed versions").grid(row=4, column=0, sticky="w", pady=(12, 4))
        self.table = ttk.Treeview(self, columns=("version", "folder"), show="headings", selectmode="browse")
        self.table.heading("version", text="Version")
        self.table.heading("folder", text="Location")
        self.table.column("version", width=170, stretch=False)
        self.table.grid(row=5, column=0, sticky="nsew")
        bottom = ttk.Frame(self)
        bottom.grid(row=6, column=0, sticky="w", pady=8)
        ttk.Button(bottom, text="Use selected version", command=self.use).pack(side="left")
        self.open = ttk.Button(bottom, text="Open studio", command=lambda: self.safe(lambda: pkg.open_studio(self.product.get())))
        self.open.pack(side="left", padx=8)
        ttk.Label(self, textvariable=self.status, wraplength=680).grid(row=7, column=0, sticky="w")
        self.busy = False
        self.changed()
        self.after(120, self.poll)

    def safe(self, action):
        try:
            action()
        except Exception as err:
            messagebox.showerror("Nain Launcher", str(err), parent=self)

    def changed(self):
        self.tags.clear()
        self.tag.set("")
        self.tagbox["values"] = ()
        self.status.set("Choose Refresh tags to browse GitHub.")
        if self.product.get() == "nane":
            if pkg.WINDOWS:
                self.checks.grid()
            else:
                self.checks.grid_remove()
            self.open.state(["disabled"])
        else:
            self.checks.grid_remove()
            self.open.state(["!disabled"])
        self.reload()

    def reload(self):
        data = pkg.state()
        self.table.delete(*self.table.get_children())
        self.rows = [r for r in data["installed"] if r["product"] == self.product.get()]
        for i, row in enumerate(self.rows):
            active = data["active"].get(row["product"]) == row["bin"]
            self.table.insert("", "end", iid=str(i), values=(row["label"] + (" (active)" if active else ""), row["bin"]))

        for source in data.get("sources", []):
            if source["product"] == self.product.get():
                self.table.insert("", "end", values=(source["label"] + " (source)", source["path"]))

    def attach(self):
        path = filedialog.askdirectory(parent=self, title="Select the directory containing the executable")
        if path:
            self.safe(lambda: pkg.activate(self.product.get(), "Local", path))
            self.reload()

    def use(self):
        if self.table.selection():
            selected = self.table.selection()[0]
            if not selected.isdecimal():
                self.status.set("This is a source checkout. Attach a compiled bin directory to run it.")
                return
            row = self.rows[int(selected)]
            self.safe(lambda: pkg.activate(row["product"], row["label"], row["bin"]))
            self.reload()

    def run(self, operation):
        if self.busy:
            return
        self.busy = True
        for widget in (self.selector, self.refresh, self.install):
            widget.state(["disabled"])
        def worker():
            try:
                result = operation()
                self.messages.put(("done", result))
            except Exception as err:
                self.messages.put(("error", str(err)))
        threading.Thread(target=worker, daemon=True).start()

    def fetch(self):
        url = f"{pkg.ORG}/{self.product.get()}.git"
        self.status.set("Loading Git tags…")
        self.run(lambda: pkg.tags(url))

    def start_install(self):
        product, tag = self.product.get(), self.tag.get()
        if tag not in self.tags:
            self.status.set("Choose a published tag first.")
            return
        configs = [c for c, value in self.choices.items() if value.get()] if product == "nane" else ["Release"]
        oid = self.tags[tag]
        self.run(lambda: pkg.install(product, tag, oid, configs, lambda text: self.messages.put(("status", text))))

    def poll(self):
        while not self.messages.empty():
            kind, value = self.messages.get_nowait()
            if kind == "status":
                self.status.set(value)
                continue
            self.busy = False
            for widget in (self.selector, self.refresh, self.install):
                widget.state(["!disabled"])
            if kind == "error":
                self.status.set(value)
            elif isinstance(value, str):
                self.status.set(value)
                self.reload()
            elif isinstance(value, dict):
                self.tags = value
                self.tagbox["values"] = list(value)
                self.tag.set(next(iter(value), ""))
                self.status.set(f"{len(value)} tags available." if value else "This repository has no published tags yet.")
            else:
                self.status.set("Installed and active.")
                self.reload()
        self.after(120, self.poll)


def main():
    root = tk.Tk()
    smoke = "--smoke-test" in sys.argv[1:]
    if smoke:
        root.withdraw()
    root.title("Nain Launcher · Engines and studios")
    root.geometry("730x415")
    panel = Catalog(root)
    root.protocol("WM_DELETE_WINDOW", lambda: root.bell() if panel.busy else root.destroy())
    if smoke:
        root.update_idletasks()
        root.destroy()
    else:
        root.mainloop()
