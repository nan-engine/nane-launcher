"""Linux desktop entry point for Nain Launcher."""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import shutil
import tempfile
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk

from catalog_ui import Catalog
import packages as pkg

VERSION = "0.1.0"
MANIFEST = "project.naneproject.json"
TEMPLATE = Path(__file__).resolve().parent / "resources/standard"


def register(directory):
    directory = Path(directory).resolve()
    manifest = json.loads((directory / MANIFEST).read_text(encoding="utf-8"))
    if manifest.get("format") != "nane_project":
        raise ValueError("Select a directory with a nane project manifest.")
    with pkg.edit_state() as data:
        projects = data.setdefault("projects", {})
        projects[str(directory)] = manifest["name"]


def new_project(folder, name):
    folder = Path(folder)
    if folder.exists():
        raise ValueError("Choose a new project directory.")
    with tempfile.TemporaryDirectory(dir=folder.parent) as tmp:
        staged = Path(tmp) / "project"
        shutil.copytree(TEMPLATE, staged)
        manifest = staged / MANIFEST
        data = json.loads(manifest.read_text(encoding="utf-8"))
        data.update(name=name, executable=folder.name + ".exe", created_utc=datetime.now(timezone.utc).isoformat())
        manifest.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
        staged.rename(folder)
    register(folder)


class Projects(ttk.Frame):
    def __init__(self, parent):
        super().__init__(parent, padding=16)
        bar = ttk.Frame(self)
        bar.pack(fill="x", pady=(0, 8))
        for label, action in (("New project…", self.create), ("Add existing…", self.add), ("Remove from list", self.remove)):
            ttk.Button(bar, text=label, command=lambda fn=action: self.safe(fn)).pack(side="left", padx=(0, 6))
        self.table = ttk.Treeview(self, columns=("name", "directory"), show="headings", selectmode="browse")
        self.table.heading("name", text="Project")
        self.table.heading("directory", text="Directory")
        self.table.column("name", width=175, stretch=False)
        self.table.pack(fill="both", expand=True)
        self.table.bind("<Double-1>", lambda _: self.safe(self.editor))
        actions = ttk.Frame(self)
        actions.pack(fill="x", pady=(8, 0))
        for label, action in (("Open editor", self.editor), ("Run game", self.game),
                              ("Character Studio", lambda: self.studio("nane-character")),
                              ("Vegetation Studio", lambda: self.studio("nane-vegetation"))):
            ttk.Button(actions, text=label, command=lambda fn=action: self.safe(fn)).pack(side="left", padx=(0, 6))
        self.reload()

    def reload(self):
        self.table.delete(*self.table.get_children())
        for directory, name in pkg.state().get("projects", {}).items():
            self.table.insert("", "end", iid=directory, values=(name, directory))

    def safe(self, action):
        try:
            action()
        except Exception as err:
            messagebox.showerror("Nain Launcher", str(err), parent=self)

    def selected(self):
        selection = self.table.selection()
        if not selection:
            raise ValueError("Select a project first.")
        return selection[0]

    def create(self):
        parent = filedialog.askdirectory(parent=self, title="Choose the parent directory")
        if not parent:
            return
        name = simpledialog.askstring("New project", "Project name", parent=self)
        if not name:
            return
        name = name.strip()
        if not name or name in (".", "..") or "/" in name or "\\" in name:
            raise ValueError("Use a single directory name.")
        target = Path(parent) / name
        new_project(target, name)
        self.reload()
        self.table.selection_set(str(target.resolve()))

    def add(self):
        directory = filedialog.askdirectory(parent=self, title="Select a nane project")
        if directory:
            register(directory)
            self.reload()
            self.table.selection_set(str(Path(directory).resolve()))

    def remove(self):
        directory = self.selected()
        with pkg.edit_state() as data:
            data.get("projects", {}).pop(directory, None)
        self.reload()

    def editor(self):
        pkg.launch("nane", "nane_editor.exe", self.selected())

    def game(self):
        pkg.launch("nane", "nane.exe", self.selected())

    def studio(self, product):
        self.selected()
        pkg.open_studio(product)


def main():
    parser = argparse.ArgumentParser(description="Nain Launcher for Linux x86-64")
    parser.add_argument("--version", action="version", version="Nain Launcher " + VERSION)
    parser.add_argument("--list", action="store_true", help="Print registered projects as JSON")
    parser.add_argument("--smoke-test", action="store_true", help="Initialize both tabs without showing a window")
    opt = parser.parse_args()
    if opt.list:
        print(json.dumps(pkg.state().get("projects", {}), ensure_ascii=False, indent=2))
        return
    root = tk.Tk()
    if opt.smoke_test:
        root.withdraw()
    root.title("Nain Launcher")
    root.geometry("820x480")
    tabs = ttk.Notebook(root)
    tabs.pack(fill="both", expand=True)
    projects = Projects(tabs)
    tabs.add(projects, text="Projects")
    installations = ttk.Frame(tabs)
    tabs.add(installations, text="Engines and studios")
    catalog = Catalog(installations)
    root.protocol("WM_DELETE_WINDOW", lambda: root.bell() if catalog.busy else root.destroy())
    if opt.smoke_test:
        tabs.select(installations)
        root.update_idletasks()
        root.destroy()
    else:
        root.mainloop()


if __name__ == "__main__":
    main()
